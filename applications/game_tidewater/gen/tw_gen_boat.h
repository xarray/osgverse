// tw_gen_boat.h
// Runtime generator for the Tidewater lobster boat (TWB1 blob + the hull / samples / hydro /
// spray text tables). Faithful C++17 port of the reference JavaScript:
//   reference/src/world/BoatModel.js            -- part placement, hydrostatics, pivots/axes
//   reference/src/world/boat/HullLines.js       -- lines plan, hydrostatics, buoyancy samples
//   reference/src/world/boat/GeoKit.js          -- merging + the geometry helper kit
//   reference/src/world/boat/HullBuilder.js     -- shell / keel / lining / decks / gunwale / rubrail
//   reference/src/world/boat/Wheelhouse.js      -- walls, windshield, roof, console, cabin detail
//   reference/src/world/boat/DeckGear.js        -- traps, hauler, coils, buoys, fenders, bow, stern
//   reference/src/world/boat/Running.js         -- propeller and rudder
//   reference/src/ocean/WakeSim.js              -- _bakeHull (the 24 x 112 immersion field)
//   reference/src/player/BoatController.js      -- effective waterplane, pitchStiffness, stations
//   reference/src/player/BoatSpray.js           -- forebody spray contacts + collision outline
// plus the reference's own CPU engine (reference/src/engine_real: three.js-compatible math,
// BufferGeometry, parametric primitives, BufferGeometryUtils and ShapeUtils).
//
// API:
//   twGen::BoatResult r = twGen::generateBoat( 7 );
//     r.bin          the TWB1 byte stream boat.inc's loadGeometry reads
//     r.hullText     twboat_hull.txt    (24 x 112 immersion field, values stored as f16)
//     r.samplesText  twboat_samples.txt (32 buoyancy samples)
//     r.hydroText    twboat_hydro.txt   (mass / com / inertia / pitchStiffness / stations)
//     r.sprayText    twboat_spray.txt   (forebody spray contacts + outline)
//     r.meshes / r.vertices / r.triangles
//
// Ground truth: reference/tools_gen_boat.mjs, which runs the reference JavaScript unmodified and
// writes build/ref/twboat*. tools/boat_check.cpp compares the two.
//
// TWB1 (identical layout to the tool; boat.inc's loadGeometry reads exactly this):
//   0    char[4] 'TWB1'
//   4    uint32  mesh count
//   8    mesh records, 72 bytes each:
//          char[24] name (NUL padded: boat-hull, boat-gelcoat, boat-wood, boat-fittings,
//                  boat-trap, boat-glow, boat-glass, boat-wheel, boat-throttle, boat-radar,
//                  boat-propeller, boat-rudder)
//          int32 nv, int32 ni
//          float pivot[3], axis[3]  (scene frame: local = (-x_ref, z_ref, y_ref))
//          uint32 animated, uint32 vertexByteOffset, uint32 indexByteOffset
//   ...  vertex blocks: nv * 15 floats = pos3 nrm3 uv2 col3 aux4 (scene frame)
//   ...  index blocks: ni * uint32
//
// Numeric discipline: the reference computes all geometry in JS double precision and only
// narrows at the Float32Array stores of BufferAttribute; that is reproduced here exactly
// (double math -> float store). Do not "optimise" the arithmetic or reorder the builders.
#ifndef TW_GEN_BOAT_H
#define TW_GEN_BOAT_H

#include "tw_gen_math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace twGen
{
    struct BoatResult
    {
        std::vector<unsigned char> bin;
        std::string hullText, samplesText, hydroText, sprayText;
        int meshes = 0;
        long vertices = 0;
        long triangles = 0;
    };

namespace boat
{
    // ---------------------------------------------------------------- scalar helpers
    inline double dmin( double a, double b ) { return a < b ? a : b; }
    inline double dmax( double a, double b ) { return a > b ? a : b; }
    inline double clampD( double v, double a, double b ) { return v < a ? a : ( v > b ? b : v ); }
    inline double signD( double v ) { return v < 0 ? -1.0 : ( v > 0 ? 1.0 : 0.0 ); }
    inline double jsRound( double x ) { return std::floor( x + 0.5 ); }

    // ---------------------------------------------------------------- Vector2
    struct V2
    {
        double x, y;
        V2() : x( 0 ), y( 0 ) {}
        V2( double x_, double y_ ) : x( x_ ), y( y_ ) {}
        V2 clone() const { return V2( x, y ); }
        V2& set( double x_, double y_ ) { x = x_; y = y_; return *this; }
        V2& copy( const V2& v ) { x = v.x; y = v.y; return *this; }
        V2& add( const V2& v ) { x += v.x; y += v.y; return *this; }
        V2& sub( const V2& v ) { x -= v.x; y -= v.y; return *this; }
        V2& subVectors( const V2& a, const V2& b ) { x = a.x - b.x; y = a.y - b.y; return *this; }
        V2& multiplyScalar( double s ) { x *= s; y *= s; return *this; }
        V2& divideScalar( double s ) { return multiplyScalar( 1.0 / s ); }
        V2& normalize() { double l = length(); if ( l == 0 ) l = 1.0; return divideScalar( l ); }
        V2& lerp( const V2& v, double a ) { x += ( v.x - x ) * a; y += ( v.y - y ) * a; return *this; }
        double dot( const V2& v ) const { return x * v.x + y * v.y; }
        double cross( const V2& v ) const { return x * v.y - y * v.x; }
        double lengthSq() const { return x * x + y * y; }
        double length() const { return std::sqrt( x * x + y * y ); }
        double distanceTo( const V2& v ) const { return std::sqrt( distanceToSquared( v ) ); }
        double distanceToSquared( const V2& v ) const { const double dx = x - v.x, dy = y - v.y; return dx * dx + dy * dy; }
    };

    // ---------------------------------------------------------------- Vector3
    struct V3
    {
        double x, y, z;
        V3() : x( 0 ), y( 0 ), z( 0 ) {}
        V3( double x_, double y_, double z_ ) : x( x_ ), y( y_ ), z( z_ ) {}
        V3 clone() const { return V3( x, y, z ); }
        V3& set( double x_, double y_, double z_ ) { x = x_; y = y_; z = z_; return *this; }
        V3& copy( const V3& v ) { x = v.x; y = v.y; z = v.z; return *this; }
        V3& add( const V3& v ) { x += v.x; y += v.y; z += v.z; return *this; }
        V3& addScalar( double s ) { x += s; y += s; z += s; return *this; }
        V3& addVectors( const V3& a, const V3& b ) { x = a.x + b.x; y = a.y + b.y; z = a.z + b.z; return *this; }
        V3& addScaledVector( const V3& v, double s ) { x += v.x * s; y += v.y * s; z += v.z * s; return *this; }
        V3& sub( const V3& v ) { x -= v.x; y -= v.y; z -= v.z; return *this; }
        V3& subScalar( double s ) { x -= s; y -= s; z -= s; return *this; }
        V3& subVectors( const V3& a, const V3& b ) { x = a.x - b.x; y = a.y - b.y; z = a.z - b.z; return *this; }
        V3& multiply( const V3& v ) { x *= v.x; y *= v.y; z *= v.z; return *this; }
        V3& multiplyScalar( double s ) { x *= s; y *= s; z *= s; return *this; }
        V3& divideScalar( double s ) { return multiplyScalar( 1.0 / s ); }
        V3& negate() { x = -x; y = -y; z = -z; return *this; }
        V3& setX( double v ) { x = v; return *this; }
        V3& setY( double v ) { y = v; return *this; }
        V3& setZ( double v ) { z = v; return *this; }
        V3& setScalar( double s ) { x = y = z = s; return *this; }
        double dot( const V3& v ) const { return x * v.x + y * v.y + z * v.z; }
        V3& cross( const V3& v ) { return crossVectors( *this, v ); }
        V3& crossVectors( const V3& a, const V3& b )
        {
            const double ax = a.x, ay = a.y, az = a.z, bx = b.x, by = b.y, bz = b.z;
            x = ay * bz - az * by; y = az * bx - ax * bz; z = ax * by - ay * bx;
            return *this;
        }
        double lengthSq() const { return x * x + y * y + z * z; }
        double length() const { return std::sqrt( x * x + y * y + z * z ); }
        V3& normalize() { double l = length(); if ( l == 0 ) l = 1.0; return divideScalar( l ); }
        V3& setLength( double l ) { return normalize().multiplyScalar( l ); }
        V3& lerp( const V3& v, double a ) { x += ( v.x - x ) * a; y += ( v.y - y ) * a; z += ( v.z - z ) * a; return *this; }
        V3& lerpVectors( const V3& a, const V3& b, double t ) { x = a.x + ( b.x - a.x ) * t; y = a.y + ( b.y - a.y ) * t; z = a.z + ( b.z - a.z ) * t; return *this; }
        double distanceTo( const V3& v ) const { return std::sqrt( distanceToSquared( v ) ); }
        double distanceToSquared( const V3& v ) const { const double dx = x - v.x, dy = y - v.y, dz = z - v.z; return dx * dx + dy * dy + dz * dz; }
        double angleTo( const V3& v ) const
        {
            const double d = std::sqrt( lengthSq() * v.lengthSq() );
            if ( d == 0 ) return PI / 2.0;
            return std::acos( dmin( 1.0, dmax( -1.0, dot( v ) / d ) ) );
        }
        bool equals( const V3& v ) const { return v.x == x && v.y == y && v.z == z; }
    };
    inline V3 X3( double x, double y, double z ) { return V3( x, y, z ); }
    inline V2 X2( double x, double y ) { return V2( x, y ); }
    inline V3 operator+( const V3& a, const V3& b ) { return V3( a.x + b.x, a.y + b.y, a.z + b.z ); }
    inline V3 operator-( const V3& a, const V3& b ) { return V3( a.x - b.x, a.y - b.y, a.z - b.z ); }
    inline V3 operator*( const V3& a, double s ) { return V3( a.x * s, a.y * s, a.z * s ); }

    // ---------------------------------------------------------------- Matrix3 / Matrix4
    struct Mat4;
    struct Mat3
    {
        double e[9];
        Mat3() { identity(); }
        Mat3& identity() { e[0]=1; e[1]=0; e[2]=0; e[3]=0; e[4]=1; e[5]=0; e[6]=0; e[7]=0; e[8]=1; return *this; }
        Mat3& set( double n11, double n12, double n13, double n21, double n22, double n23, double n31, double n32, double n33 )
        {
            e[0]=n11; e[1]=n21; e[2]=n31; e[3]=n12; e[4]=n22; e[5]=n32; e[6]=n13; e[7]=n23; e[8]=n33;
            return *this;
        }
        Mat3& setFromMatrix4( const Mat4& m );
        Mat3& invert()
        {
            const double n11 = e[0], n21 = e[1], n31 = e[2], n12 = e[3], n22 = e[4], n32 = e[5], n13 = e[6], n23 = e[7], n33 = e[8];
            const double t11 = n33 * n22 - n32 * n23, t12 = n32 * n13 - n33 * n12, t13 = n23 * n12 - n22 * n13;
            const double det = n11 * t11 + n21 * t12 + n31 * t13;
            if ( det == 0 ) return set( 0, 0, 0, 0, 0, 0, 0, 0, 0 );
            const double id = 1.0 / det;
            e[0] = t11 * id; e[1] = ( n31 * n23 - n33 * n21 ) * id; e[2] = ( n32 * n21 - n31 * n22 ) * id;
            e[3] = t12 * id; e[4] = ( n33 * n11 - n31 * n13 ) * id; e[5] = ( n31 * n12 - n32 * n11 ) * id;
            e[6] = t13 * id; e[7] = ( n21 * n13 - n23 * n11 ) * id; e[8] = ( n22 * n11 - n21 * n12 ) * id;
            return *this;
        }
        Mat3& transpose()
        {
            double t;
            t = e[1]; e[1] = e[3]; e[3] = t;
            t = e[2]; e[2] = e[6]; e[6] = t;
            t = e[5]; e[5] = e[7]; e[7] = t;
            return *this;
        }
        Mat3& getNormalMatrix( const Mat4& m4 ) { return setFromMatrix4( m4 ).invert().transpose(); }
    };

    struct Mat4
    {
        double e[16];
        Mat4() { identity(); }
        Mat4& identity() { for ( int i = 0; i < 16; ++i ) e[i] = ( i % 5 == 0 ) ? 1.0 : 0.0; return *this; }
        Mat4 clone() const { Mat4 m; for ( int i = 0; i < 16; ++i ) m.e[i] = e[i]; return m; }
        Mat4& set( double n11, double n12, double n13, double n14,
                   double n21, double n22, double n23, double n24,
                   double n31, double n32, double n33, double n34,
                   double n41, double n42, double n43, double n44 )
        {
            e[0]=n11; e[4]=n12; e[8]=n13; e[12]=n14;
            e[1]=n21; e[5]=n22; e[9]=n23; e[13]=n24;
            e[2]=n31; e[6]=n32; e[10]=n33; e[14]=n34;
            e[3]=n41; e[7]=n42; e[11]=n43; e[15]=n44;
            return *this;
        }
        Mat4& copy( const Mat4& m ) { for ( int i = 0; i < 16; ++i ) e[i] = m.e[i]; return *this; }
        Mat4& multiplyMatrices( const Mat4& a, const Mat4& b )
        {
            const double* ae = a.e; const double* be = b.e; double* te = e;
            const double a11=ae[0],a12=ae[4],a13=ae[8],a14=ae[12];
            const double a21=ae[1],a22=ae[5],a23=ae[9],a24=ae[13];
            const double a31=ae[2],a32=ae[6],a33=ae[10],a34=ae[14];
            const double a41=ae[3],a42=ae[7],a43=ae[11],a44=ae[15];
            const double b11=be[0],b12=be[4],b13=be[8],b14=be[12];
            const double b21=be[1],b22=be[5],b23=be[9],b24=be[13];
            const double b31=be[2],b32=be[6],b33=be[10],b34=be[14];
            const double b41=be[3],b42=be[7],b43=be[11],b44=be[15];
            te[0]=a11*b11+a12*b21+a13*b31+a14*b41; te[4]=a11*b12+a12*b22+a13*b32+a14*b42; te[8]=a11*b13+a12*b23+a13*b33+a14*b43; te[12]=a11*b14+a12*b24+a13*b34+a14*b44;
            te[1]=a21*b11+a22*b21+a23*b31+a24*b41; te[5]=a21*b12+a22*b22+a23*b32+a24*b42; te[9]=a21*b13+a22*b23+a23*b33+a24*b43; te[13]=a21*b14+a22*b24+a23*b34+a24*b44;
            te[2]=a31*b11+a32*b21+a33*b31+a34*b41; te[6]=a31*b12+a32*b22+a33*b32+a34*b42; te[10]=a31*b13+a32*b23+a33*b33+a34*b43; te[14]=a31*b14+a32*b24+a33*b34+a34*b44;
            te[3]=a41*b11+a42*b21+a43*b31+a44*b41; te[7]=a41*b12+a42*b22+a43*b32+a44*b42; te[11]=a41*b13+a42*b23+a43*b33+a44*b43; te[15]=a41*b14+a42*b24+a43*b34+a44*b44;
            return *this;
        }
        Mat4& multiply( const Mat4& m ) { return multiplyMatrices( *this, m ); }
        Mat4& premultiply( const Mat4& m ) { return multiplyMatrices( m, *this ); }
        Mat4& makeTranslation( double x, double y, double z ) { return set( 1,0,0,x, 0,1,0,y, 0,0,1,z, 0,0,0,1 ); }
        Mat4& makeRotationX( double t ) { const double c = std::cos( t ), s = std::sin( t ); return set( 1,0,0,0, 0,c,-s,0, 0,s,c,0, 0,0,0,1 ); }
        Mat4& makeRotationY( double t ) { const double c = std::cos( t ), s = std::sin( t ); return set( c,0,s,0, 0,1,0,0, -s,0,c,0, 0,0,0,1 ); }
        Mat4& makeRotationZ( double t ) { const double c = std::cos( t ), s = std::sin( t ); return set( c,-s,0,0, s,c,0,0, 0,0,1,0, 0,0,0,1 ); }
        Mat4& makeRotationAxis( const V3& axis, double angle )
        {
            const double c = std::cos( angle ), s = std::sin( angle ), t = 1.0 - c;
            const double x = axis.x, y = axis.y, z = axis.z, tx = t * x, ty = t * y;
            return set( tx*x+c, tx*y-s*z, tx*z+s*y, 0,
                        tx*y+s*z, ty*y+c, ty*z-s*x, 0,
                        tx*z-s*y, ty*z+s*x, t*z*z+c, 0,
                        0, 0, 0, 1 );
        }
        Mat4& makeBasis( const V3& xAxis, const V3& yAxis, const V3& zAxis )
        {
            return set( xAxis.x, yAxis.x, zAxis.x, 0, xAxis.y, yAxis.y, zAxis.y, 0,
                        xAxis.z, yAxis.z, zAxis.z, 0, 0, 0, 0, 1 );
        }
        Mat4& setPosition( const V3& p ) { e[12] = p.x; e[13] = p.y; e[14] = p.z; return *this; }
        Mat4& setPosition( double x, double y, double z ) { e[12] = x; e[13] = y; e[14] = z; return *this; }
        Mat4& compose( const V3& pos, const struct Quat& q, const V3& scale );
        Mat4& makeRotationFromQuaternion( const struct Quat& q );
        void setFromArray( const double* a ) { for ( int i = 0; i < 16; ++i ) e[i] = a[i]; }
    };
    inline Mat3& Mat3::setFromMatrix4( const Mat4& m )
    {
        const double* e4 = m.e;
        return set( e4[0], e4[4], e4[8], e4[1], e4[5], e4[9], e4[2], e4[6], e4[10] );
    }

    // ---------------------------------------------------------------- Quaternion / Euler
    struct Euler
    {
        double x, y, z; int order; // 0 XYZ, 1 YXZ, 2 ZXY, 3 ZYX, 4 YZX, 5 XZY
        Euler() : x( 0 ), y( 0 ), z( 0 ), order( 0 ) {}
        Euler( double x_, double y_, double z_, int order_ ) : x( x_ ), y( y_ ), z( z_ ), order( order_ ) {}
        Euler& set( double x_, double y_, double z_, int order_ = 0 ) { x = x_; y = y_; z = z_; order = order_; return *this; }
    };
    struct Quat
    {
        double x, y, z, w;
        Quat() : x( 0 ), y( 0 ), z( 0 ), w( 1 ) {}
        Quat( double x_, double y_, double z_, double w_ ) : x( x_ ), y( y_ ), z( z_ ), w( w_ ) {}
        Quat clone() const { return Quat( x, y, z, w ); }
        Quat& set( double x_, double y_, double z_, double w_ ) { x = x_; y = y_; z = z_; w = w_; return *this; }
        Quat& copy( const Quat& q ) { x = q.x; y = q.y; z = q.z; w = q.w; return *this; }
        Quat& setFromAxisAngle( const V3& axis, double angle )
        {
            const double h = angle / 2.0, s = std::sin( h );
            x = axis.x * s; y = axis.y * s; z = axis.z * s; w = std::cos( h );
            return *this;
        }
        Quat& setFromEuler( const Euler& e )
        {
            const double x_ = e.x, y_ = e.y, z_ = e.z;
            const double c1 = std::cos( x_ / 2 ), c2 = std::cos( y_ / 2 ), c3 = std::cos( z_ / 2 );
            const double s1 = std::sin( x_ / 2 ), s2 = std::sin( y_ / 2 ), s3 = std::sin( z_ / 2 );
            switch ( e.order )
            {
            case 0: // XYZ
                x = s1*c2*c3 + c1*s2*s3; y = c1*s2*c3 - s1*c2*s3; z = c1*c2*s3 + s1*s2*c3; w = c1*c2*c3 - s1*s2*s3; break;
            case 1: // YXZ
                x = s1*c2*c3 + c1*s2*s3; y = c1*s2*c3 - s1*c2*s3; z = c1*c2*s3 - s1*s2*c3; w = c1*c2*c3 + s1*s2*s3; break;
            case 2: // ZXY
                x = s1*c2*c3 - c1*s2*s3; y = c1*s2*c3 + s1*c2*s3; z = c1*c2*s3 + s1*s2*c3; w = c1*c2*c3 - s1*s2*s3; break;
            case 3: // ZYX
                x = s1*c2*c3 - c1*s2*s3; y = c1*s2*c3 + s1*c2*s3; z = c1*c2*s3 - s1*s2*c3; w = c1*c2*c3 + s1*s2*s3; break;
            case 4: // YZX
                x = s1*c2*c3 + c1*s2*s3; y = c1*s2*c3 + s1*c2*s3; z = c1*c2*s3 - s1*s2*c3; w = c1*c2*c3 - s1*s2*s3; break;
            default: // XZY
                x = s1*c2*c3 - c1*s2*s3; y = c1*s2*c3 - s1*c2*s3; z = c1*c2*s3 + s1*s2*c3; w = c1*c2*c3 + s1*s2*s3; break;
            }
            return *this;
        }
        Quat& setFromUnitVectors( const V3& from, const V3& to )
        {
            double r = from.x*to.x + from.y*to.y + from.z*to.z + 1.0;
            if ( r < 2.220446049250313e-16 ) // Number.EPSILON
            {
                r = 0;
                if ( std::fabs( from.x ) > std::fabs( from.z ) ) { x = -from.y; y = from.x; z = 0; w = r; }
                else { x = 0; y = -from.z; z = from.y; w = r; }
            }
            else
            {
                x = from.y*to.z - from.z*to.y;
                y = from.z*to.x - from.x*to.z;
                z = from.x*to.y - from.y*to.x;
                w = r;
            }
            return normalize();
        }
        Quat& multiplyQuaternions( const Quat& a, const Quat& b )
        {
            const double ax=a.x, ay=a.y, az=a.z, aw=a.w, bx=b.x, by=b.y, bz=b.z, bw=b.w;
            x = ax*bw + aw*bx + ay*bz - az*by;
            y = ay*bw + aw*by + az*bx - ax*bz;
            z = az*bw + aw*bz + ax*by - ay*bx;
            w = aw*bw - ax*bx - ay*by - az*bz;
            return *this;
        }
        Quat& multiply( const Quat& q ) { return multiplyQuaternions( *this, q ); }
        Quat& premultiply( const Quat& q ) { return multiplyQuaternions( q, *this ); }
        Quat& conjugate() { x = -x; y = -y; z = -z; return *this; }
        Quat& invert() { return conjugate(); }
        double lengthSq() const { return x*x + y*y + z*z + w*w; }
        double length() const { return std::sqrt( lengthSq() ); }
        Quat& normalize()
        {
            double l = length();
            if ( l == 0 ) { x = 0; y = 0; z = 0; w = 1; }
            else { l = 1.0 / l; x *= l; y *= l; z *= l; w *= l; }
            return *this;
        }
    };
    inline Mat4& Mat4::compose( const V3& pos, const Quat& q, const V3& scale )
    {
        const double x = q.x, y = q.y, z = q.z, w = q.w;
        const double x2 = x + x, y2 = y + y, z2 = z + z;
        const double xx = x*x2, xy = x*y2, xz = x*z2, yy = y*y2, yz = y*z2, zz = z*z2;
        const double wx = w*x2, wy = w*y2, wz = w*z2;
        const double sx = scale.x, sy = scale.y, sz = scale.z;
        e[0]=(1-(yy+zz))*sx; e[1]=(xy+wz)*sx; e[2]=(xz-wy)*sx; e[3]=0;
        e[4]=(xy-wz)*sy; e[5]=(1-(xx+zz))*sy; e[6]=(yz+wx)*sy; e[7]=0;
        e[8]=(xz+wy)*sz; e[9]=(yz-wx)*sz; e[10]=(1-(xx+yy))*sz; e[11]=0;
        e[12]=pos.x; e[13]=pos.y; e[14]=pos.z; e[15]=1;
        return *this;
    }
    inline Mat4& Mat4::makeRotationFromQuaternion( const Quat& q ) { return compose( V3( 0,0,0 ), q, V3( 1,1,1 ) ); }

    // ---------------------------------------------------------------- Color (colour-managed, as the reference app)
    inline double SRGBToLinear( double c ) { return ( c < 0.04045 ) ? c * 0.0773993808 : std::pow( c * 0.9478672986 + 0.0521327014, 2.4 ); }
    inline double LinearToSRGB( double c ) { return ( c < 0.0031308 ) ? c * 12.92 : 1.055 * std::pow( c, 0.41666 ) - 0.055; }
    struct Color
    {
        double r, g, b;
        Color() : r( 1 ), g( 1 ), b( 1 ) {}
        Color( double r_, double g_, double b_ ) : r( r_ ), g( g_ ), b( b_ ) {}
        Color& setHex( uint32_t hex )
        {
            const double rr = (double)( ( hex >> 16 ) & 255 ) / 255.0;
            const double gg = (double)( ( hex >> 8 ) & 255 ) / 255.0;
            const double bb = (double)( hex & 255 ) / 255.0;
            r = SRGBToLinear( rr ); g = SRGBToLinear( gg ); b = SRGBToLinear( bb );
            return *this;
        }
        Color& setRGB( double r_, double g_, double b_ ) { r = r_; g = g_; b = b_; return *this; }
        Color clone() const { return Color( r, g, b ); }
        Color& copy( const Color& c ) { r = c.r; g = c.g; b = c.b; return *this; }
        Color& multiplyScalar( double s ) { r *= s; g *= s; b *= s; return *this; }
        double getHex() const
        {
            const double rr = LinearToSRGB( r ), gg = LinearToSRGB( g ), bb = LinearToSRGB( b );
            return jsRound( clampD( rr, 0, 1 ) * 255.0 ) * 65536.0 + jsRound( clampD( gg, 0, 1 ) * 255.0 ) * 256.0
                 + jsRound( clampD( bb, 0, 1 ) * 255.0 );
        }
    };
    inline Color C( uint32_t hex ) { Color c; c.setHex( hex ); return c; }

    // JS Math.sign on the values we use
    inline double MSign( double v ) { return v > 0 ? 1.0 : ( v < 0 ? -1.0 : 0.0 ); }


    // ---------------------------------------------------------------- BufferGeometry
    // The reference's BufferGeometry stores its attributes in Float32Arrays and its index in a
    // Uint16/32Array; values are read back as doubles. This mirrors that exactly.
    struct Geometry
    {
        std::vector<float> pos, nrm, uv, col, aux;
        bool hasNrm = false, hasUv = false, hasCol = false, hasAux = false;
        std::vector<uint32_t> index;

        int vcount() const { return (int)( pos.size() / 3 ); }
        int icount() const { return (int)index.size(); }
        bool indexed() const { return ! index.empty(); }

        void setIndex( const std::vector<uint32_t>& idx ) { index = idx; }
        void setIndex( std::initializer_list<uint32_t> idx ) { index.assign( idx.begin(), idx.end() ); }
        void clearIndex() { index.clear(); }

        float gx( int i ) const { return pos[ (size_t)i * 3 ]; }
        float gy( int i ) const { return pos[ (size_t)i * 3 + 1 ]; }
        float gz( int i ) const { return pos[ (size_t)i * 3 + 2 ]; }
        V3 getPos( int i ) const { return V3( pos[ (size_t)i * 3 ], pos[ (size_t)i * 3 + 1 ], pos[ (size_t)i * 3 + 2 ] ); }
        V3 getNrm( int i ) const { return V3( nrm[ (size_t)i * 3 ], nrm[ (size_t)i * 3 + 1 ], nrm[ (size_t)i * 3 + 2 ] ); }
        void setNrm( int i, const V3& v ) { nrm[ (size_t)i * 3 ] = (float)v.x; nrm[ (size_t)i * 3 + 1 ] = (float)v.y; nrm[ (size_t)i * 3 + 2 ] = (float)v.z; }

        void addPos( double x, double y, double z ) { pos.push_back( (float)x ); pos.push_back( (float)y ); pos.push_back( (float)z ); }
        void addNrm( double x, double y, double z ) { nrm.push_back( (float)x ); nrm.push_back( (float)y ); nrm.push_back( (float)z ); hasNrm = true; }
        void addUV( double u, double v ) { uv.push_back( (float)u ); uv.push_back( (float)v ); hasUv = true; }

        // BufferGeometry.computeVertexNormals(): area-weighted face normals accumulated per vertex
        void computeVertexNormals()
        {
            const int n = vcount();
            nrm.assign( (size_t)n * 3, 0.0f );
            hasNrm = true;
            if ( indexed() )
            {
                for ( size_t i = 0; i < index.size(); i += 3 )
                {
                    const int vA = (int)index[i], vB = (int)index[i + 1], vC = (int)index[i + 2];
                    V3 pA = getPos( vA ), pB = getPos( vB ), pC = getPos( vC );
                    V3 cb, ab;
                    cb.subVectors( pC, pB ); ab.subVectors( pA, pB ); cb.cross( ab );
                    V3 nA = getNrm( vA ), nB = getNrm( vB ), nC = getNrm( vC );
                    nA.add( cb ); nB.add( cb ); nC.add( cb );
                    setNrm( vA, nA ); setNrm( vB, nB ); setNrm( vC, nC );
                }
            }
            else
            {
                for ( int i = 0; i + 2 < n; i += 3 )
                {
                    V3 pA = getPos( i ), pB = getPos( i + 1 ), pC = getPos( i + 2 );
                    V3 cb, ab;
                    cb.subVectors( pC, pB ); ab.subVectors( pA, pB ); cb.cross( ab );
                    setNrm( i, cb ); setNrm( i + 1, cb ); setNrm( i + 2, cb );
                }
            }
            normalizeNormals();
        }
        void normalizeNormals()
        {
            for ( int i = 0; i < vcount(); ++i )
            {
                V3 v = getNrm( i );
                v.normalize();
                setNrm( i, v );
            }
        }
        void applyMatrix4( const Mat4& m )
        {
            for ( int i = 0; i < vcount(); ++i )
            {
                V3 v = getPos( i );
                const double* e = m.e;
                const double w = 1.0 / ( e[3]*v.x + e[7]*v.y + e[11]*v.z + e[15] );
                const double nx = ( e[0]*v.x + e[4]*v.y + e[8]*v.z + e[12] ) * w;
                const double ny = ( e[1]*v.x + e[5]*v.y + e[9]*v.z + e[13] ) * w;
                const double nz = ( e[2]*v.x + e[6]*v.y + e[10]*v.z + e[14] ) * w;
                pos[(size_t)i*3] = (float)nx; pos[(size_t)i*3+1] = (float)ny; pos[(size_t)i*3+2] = (float)nz;
            }
            if ( hasNrm )
            {
                Mat3 nm; nm.getNormalMatrix( m );
                for ( int i = 0; i < vcount(); ++i )
                {
                    V3 v = getNrm( i );
                    const double x = v.x, y = v.y, z = v.z, *e = nm.e;
                    v.x = e[0]*x + e[3]*y + e[6]*z;
                    v.y = e[1]*x + e[4]*y + e[7]*z;
                    v.z = e[2]*x + e[5]*y + e[8]*z;
                    v.normalize();
                    setNrm( i, v );
                }
            }
        }
        Geometry toNonIndexed() const
        {
            Geometry g;
            if ( ! indexed() )
            {
                g = *this;
                return g;
            }
            const size_t n = index.size();
            g.pos.resize( n * 3 ); g.nrm.resize( n * 3 ); g.uv.resize( n * 2 );
            g.hasNrm = hasNrm; g.hasUv = hasUv; g.hasCol = hasCol; g.hasAux = hasAux;
            if ( hasCol ) g.col.resize( n * 3 );
            if ( hasAux ) g.aux.resize( n * 4 );
            for ( size_t i = 0; i < n; ++i )
            {
                const size_t s = (size_t)index[i];
                g.pos[i*3] = pos[s*3]; g.pos[i*3+1] = pos[s*3+1]; g.pos[i*3+2] = pos[s*3+2];
                g.nrm[i*3] = nrm[s*3]; g.nrm[i*3+1] = nrm[s*3+1]; g.nrm[i*3+2] = nrm[s*3+2];
                g.uv[i*2] = uv[s*2]; g.uv[i*2+1] = uv[s*2+1];
                if ( hasCol ) { g.col[i*3] = col[s*3]; g.col[i*3+1] = col[s*3+1]; g.col[i*3+2] = col[s*3+2]; }
                if ( hasAux ) { for ( int c = 0; c < 4; ++c ) g.aux[i*4+c] = aux[s*4+c]; }
            }
            return g;
        }
        // translate() / rotateY() / scale() helpers used by the builders (all go through applyMatrix4)
        Geometry& translate( double x, double y, double z ) { Mat4 m; m.makeTranslation( x, y, z ); applyMatrix4( m ); return *this; }
        Geometry& rotateY( double a ) { Mat4 m; m.makeRotationY( a ); applyMatrix4( m ); return *this; }
        Geometry& rotateX( double a ) { Mat4 m; m.makeRotationX( a ); applyMatrix4( m ); return *this; }
        Geometry& scale( double x, double y, double z ) { Mat4 m; m.set( x,0,0,0, 0,y,0,0, 0,0,z,0, 0,0,0,1 ); applyMatrix4( m ); return *this; }
        Geometry& apply( const Mat4& m ) { applyMatrix4( m ); return *this; }
    };

    // BufferGeometryUtils.mergeGeometries(list, false)
    inline Geometry mergeGeometries( const std::vector<Geometry>& list )
    {
        if ( list.empty() ) throw std::runtime_error( "mergeGeometries: empty list" );
        const Geometry& first = list[0];
        Geometry out;
        out.hasNrm = first.hasNrm; out.hasUv = first.hasUv; out.hasCol = first.hasCol; out.hasAux = first.hasAux;
        for ( const Geometry& g : list )
        {
            if ( g.hasNrm != first.hasNrm || g.hasUv != first.hasUv || g.hasCol != first.hasCol || g.hasAux != first.hasAux )
                throw std::runtime_error( "mergeGeometries: attribute mismatch" );
            out.pos.insert( out.pos.end(), g.pos.begin(), g.pos.end() );
        }
        size_t run = 0;
        for ( const Geometry& g : list )
        {
            if ( first.hasNrm ) out.nrm.insert( out.nrm.end(), g.nrm.begin(), g.nrm.end() );
            if ( first.hasUv ) out.uv.insert( out.uv.end(), g.uv.begin(), g.uv.end() );
            if ( first.hasCol ) out.col.insert( out.col.end(), g.col.begin(), g.col.end() );
            if ( first.hasAux ) out.aux.insert( out.aux.end(), g.aux.begin(), g.aux.end() );
            for ( uint32_t i : g.index ) out.index.push_back( i + (uint32_t)run );
            run += (size_t)g.pos.size() / 3;
        }
        return out;
    }

    // ---------------------------------------------------------------- ShapeUtils (ear clipping with hole bridging)
    inline double shapeArea( const std::vector<V2>& pts )
    {
        const size_t n = pts.size();
        double a = 0;
        for ( size_t p = n - 1, q = 0; q < n; p = q++ ) a += pts[p].x * pts[q].y - pts[q].x * pts[p].y;
        return a * 0.5;
    }
    inline bool isClockWise( const std::vector<V2>& pts ) { return shapeArea( pts ) < 0; }
    inline void removeDupEndPts( std::vector<V2>& pts )
    {
        const size_t l = pts.size();
        if ( l > 2 && pts[l-1].x == pts[0].x && pts[l-1].y == pts[0].y ) pts.pop_back();
    }
    inline double shCross( const V2& a, const V2& b, const V2& c ) { return ( b.x - a.x ) * ( c.y - b.y ) - ( b.y - a.y ) * ( c.x - b.x ); }
    inline bool shSame( const V2& a, const V2& b ) { return a.x == b.x && a.y == b.y; }
    inline bool inTri( const V2& a, const V2& b, const V2& c, const V2& p )
    {
        return ( c.x - p.x ) * ( a.y - p.y ) >= ( a.x - p.x ) * ( c.y - p.y ) &&
               ( a.x - p.x ) * ( b.y - p.y ) >= ( b.x - p.x ) * ( a.y - p.y ) &&
               ( b.x - p.x ) * ( c.y - p.y ) >= ( c.x - p.x ) * ( b.y - p.y );
    }
    inline double polyArea( const std::vector<int>& idx, const std::vector<V2>& P )
    {
        double a = 0;
        for ( size_t i = 0, j = idx.size() - 1; i < idx.size(); j = i++ )
            a += P[(size_t)idx[j]].x * P[(size_t)idx[i]].y - P[(size_t)idx[i]].x * P[(size_t)idx[j]].y;
        return a;
    }
    inline bool inTriCCW( const V2* t, const V2& p )
    {
        if ( shCross( t[0], t[1], t[2] ) >= 0 ) return inTri( t[0], t[1], t[2], p );
        return inTri( t[0], t[2], t[1], p );
    }
    inline std::vector<int> shBridge( std::vector<int> poly, const std::vector<int>& hole, const std::vector<V2>& P )
    {
        int hm = 0;
        for ( size_t i = 1; i < hole.size(); ++i ) if ( P[(size_t)hole[i]].x > P[(size_t)hole[(size_t)hm]].x ) hm = (int)i;
        const V2 M = P[(size_t)hole[(size_t)hm]];
        double best = std::numeric_limits<double>::infinity();
        int bi = -1;
        const int n = (int)poly.size();
        for ( int i = 0; i < n; ++i )
        {
            const V2& a = P[(size_t)poly[(size_t)i]];
            const V2& b = P[(size_t)poly[(size_t)( ( i + 1 ) % n )]];
            if ( ( a.y <= M.y && M.y <= b.y ) || ( b.y <= M.y && M.y <= a.y ) )
            {
                if ( a.y == b.y ) continue;
                const double x = a.x + ( M.y - a.y ) * ( b.x - a.x ) / ( b.y - a.y );
                if ( x >= M.x && x < best )
                {
                    best = x;
                    bi = ( a.x > b.x ) ? i : ( i + 1 ) % n;
                }
            }
        }
        if ( bi < 0 ) return poly;
        const V2 I( best, M.y );
        V2 Pv = P[(size_t)poly[(size_t)bi]];
        if ( best != Pv.x || M.y != Pv.y )
        {
            double tanMin = std::numeric_limits<double>::infinity();
            V2 tri[3];
            if ( Pv.y < M.y ) { tri[0] = M; tri[1] = Pv; tri[2] = I; }
            else { tri[0] = M; tri[1] = I; tri[2] = Pv; }
            const int start = bi;
            for ( int k = 0; k < n; ++k )
            {
                const int i = ( start + k ) % n;
                const V2& v = P[(size_t)poly[(size_t)i]];
                if ( v.x < M.x || i == start ) continue;
                const V2& pv = P[(size_t)poly[(size_t)( ( i + n - 1 ) % n )]];
                const V2& nv = P[(size_t)poly[(size_t)( ( i + 1 ) % n )]];
                const bool reflex = shCross( pv, v, nv ) < 0;
                if ( ! reflex && ! ( v.x == M.x && v.y == M.y ) ) continue;
                if ( ! inTriCCW( tri, v ) ) continue;
                const double tan = std::fabs( M.y - v.y ) / ( ( v.x - M.x != 0 ) ? ( v.x - M.x ) : 1e-12 );
                if ( tan < tanMin || ( tan == tanMin && v.x < Pv.x ) ) { tanMin = tan; bi = i; Pv = v; }
            }
        }
        for ( int k = 0; k < n; ++k )
        {
            if ( ! shSame( P[(size_t)poly[(size_t)k]], Pv ) ) continue;
            const V2& pv = P[(size_t)poly[(size_t)( ( k + n - 1 ) % n )]];
            const V2& nv = P[(size_t)poly[(size_t)( ( k + 1 ) % n )]];
            const bool l1 = shCross( pv, Pv, M ) >= 0, l2 = shCross( Pv, nv, M ) >= 0;
            if ( shCross( pv, Pv, nv ) >= 0 ? ( l1 && l2 ) : ( l1 || l2 ) ) { bi = k; break; }
        }
        std::vector<int> rot;
        rot.insert( rot.end(), hole.begin() + hm, hole.end() );
        rot.insert( rot.end(), hole.begin(), hole.begin() + hm );
        std::vector<int> out;
        out.insert( out.end(), poly.begin(), poly.begin() + ( bi + 1 ) );
        out.insert( out.end(), rot.begin(), rot.end() );
        out.push_back( hole[(size_t)hm] );
        out.push_back( poly[(size_t)bi] );
        out.insert( out.end(), poly.begin() + ( bi + 1 ), poly.end() );
        return out;
    }
    inline void earClip( std::vector<int> idx, const std::vector<V2>& P, std::vector<std::array<int,3>>& out )
    {
        int guard = 0;
        while ( idx.size() > 3 && guard++ < 100000 )
        {
            const int n = (int)idx.size();
            bool clipped = false;
            for ( int pass = 0; pass < 2 && ! clipped; ++pass )
            {
                for ( int i = 0; i < n; ++i )
                {
                    const int ia = idx[(size_t)( ( i + n - 1 ) % n )], ib = idx[(size_t)i], ic = idx[(size_t)( ( i + 1 ) % n )];
                    const V2& a = P[(size_t)ia]; const V2& b = P[(size_t)ib]; const V2& c = P[(size_t)ic];
                    const double cr = shCross( a, b, c );
                    if ( pass == 0 ? cr <= 0 : cr < 0 ) continue;
                    bool ear = true;
                    if ( cr > 0 )
                    {
                        for ( int k = 0; k < n; ++k )
                        {
                            const V2& v = P[(size_t)idx[(size_t)k]];
                            if ( shSame( v, a ) || shSame( v, b ) || shSame( v, c ) ) continue;
                            if ( inTri( a, b, c, v ) ) { ear = false; break; }
                        }
                    }
                    if ( ear )
                    {
                        out.push_back( { ia, ib, ic } );
                        idx.erase( idx.begin() + i );
                        clipped = true;
                        break;
                    }
                }
            }
            if ( ! clipped )
            {
                int bi = 0; double bc = -std::numeric_limits<double>::infinity();
                for ( int i = 0; i < n; ++i )
                {
                    const double c = shCross( P[(size_t)idx[(size_t)( ( i + n - 1 ) % n )]], P[(size_t)idx[(size_t)i]],
                                              P[(size_t)idx[(size_t)( ( i + 1 ) % n )]] );
                    if ( c > bc ) { bc = c; bi = i; }
                }
                out.push_back( { idx[(size_t)( ( bi + n - 1 ) % n )], idx[(size_t)bi], idx[(size_t)( ( bi + 1 ) % n )] } );
                idx.erase( idx.begin() + bi );
            }
        }
        if ( idx.size() == 3 ) out.push_back( { idx[0], idx[1], idx[2] } );
    }
    // ShapeUtils.triangulateShape(contour, holes); inputs are copied, indices refer to
    // contour.concat(...holes).
    inline std::vector<std::array<int,3>> triangulateShape( std::vector<V2> contour, std::vector<std::vector<V2>> holes )
    {
        removeDupEndPts( contour );
        for ( auto& h : holes ) removeDupEndPts( h );
        std::vector<V2> P = contour;
        for ( auto& h : holes ) P.insert( P.end(), h.begin(), h.end() );
        std::vector<int> poly( contour.size() );
        for ( size_t i = 0; i < contour.size(); ++i ) poly[i] = (int)i;
        const bool outerCW = polyArea( poly, P ) < 0;
        if ( outerCW ) std::reverse( poly.begin(), poly.end() );
        int off = (int)contour.size();
        std::vector<std::vector<int>> hs;
        for ( auto& h : holes )
        {
            std::vector<int> idx( h.size() );
            for ( size_t i = 0; i < h.size(); ++i ) idx[i] = off + (int)i;
            off += (int)h.size();
            if ( polyArea( idx, P ) > 0 ) std::reverse( idx.begin(), idx.end() );
            hs.push_back( idx );
        }
        hs.erase( std::remove_if( hs.begin(), hs.end(), []( const std::vector<int>& h ) { return h.size() < 3; } ), hs.end() );
        std::sort( hs.begin(), hs.end(), [&P]( const std::vector<int>& a, const std::vector<int>& b )
        {
            double ma = -std::numeric_limits<double>::infinity(), mb = -std::numeric_limits<double>::infinity();
            for ( int i : a ) ma = dmax( ma, P[(size_t)i].x );
            for ( int i : b ) mb = dmax( mb, P[(size_t)i].x );
            return mb < ma;
        } );
        for ( auto& h : hs ) poly = shBridge( poly, h, P );
        std::vector<std::array<int,3>> tris;
        earClip( poly, P, tris );
        if ( outerCW ) for ( auto& t : tris ) std::swap( t[0], t[2] );
        return tris;
    }


    // ---------------------------------------------------------------- Curve / CatmullRomCurve3
    // Curve.computeFrenetFrames (parallel transport) is used by TubeGeometry.
    struct CatmullRomCurve3
    {
        std::vector<V3> points;
        bool closedCurve = false;
        double tension = 0.5;
        int curveType = 0; // 0 centripetal, 1 chordal, 2 uniform ("catmullrom")
        int arcLengthDivisions = 200;
        mutable std::vector<double> cacheArcLengths;

        CatmullRomCurve3() {}
        CatmullRomCurve3( const std::vector<V3>& pts, bool closed_ = false, int curveType_ = 0, double tension_ = 0.5 )
            : points( pts ), closedCurve( closed_ ), tension( tension_ ), curveType( curveType_ ) {}

        V3 getPoint( double t ) const
        {
            const std::vector<V3>& pts = points;
            const int l = (int)pts.size();
            const double p = ( (double)l - ( closedCurve ? 0.0 : 1.0 ) ) * t;
            int i = (int)std::floor( p );
            double w = p - i;
            if ( closedCurve ) { if ( i <= 0 ) i += ( (int)std::floor( std::fabs( (double)i ) / l ) + 1 ) * l; }
            else if ( w == 0 && i == l - 1 ) { i = l - 2; w = 1; }
            V3 p0, p1, p2, p3;
            if ( closedCurve || i > 0 ) p0 = pts[(size_t)( ( ( i - 1 ) % l + l ) % l )];
            else { p0.subVectors( pts[0], pts[1] ).add( pts[0] ); }
            p1 = pts[(size_t)( i % l )];
            p2 = pts[(size_t)( ( i + 1 ) % l )];
            if ( closedCurve || i + 2 < l ) p3 = pts[(size_t)( ( i + 2 ) % l )];
            else { p3.subVectors( pts[(size_t)( l - 1 )], pts[(size_t)( l - 2 )] ).add( pts[(size_t)( l - 1 )] ); }

            double px[4], py[4], pz[4];
            if ( curveType == 0 || curveType == 1 )
            {
                const double pw = curveType == 1 ? 0.5 : 0.25;
                double dt0 = std::pow( p0.distanceToSquared( p1 ), pw );
                double dt1 = std::pow( p1.distanceToSquared( p2 ), pw );
                double dt2 = std::pow( p2.distanceToSquared( p3 ), pw );
                if ( dt1 < 1e-4 ) dt1 = 1.0;
                if ( dt0 < 1e-4 ) dt0 = dt1;
                if ( dt2 < 1e-4 ) dt2 = dt1;
                nonuniformCR( px, p0.x, p1.x, p2.x, p3.x, dt0, dt1, dt2 );
                nonuniformCR( py, p0.y, p1.y, p2.y, p3.y, dt0, dt1, dt2 );
                nonuniformCR( pz, p0.z, p1.z, p2.z, p3.z, dt0, dt1, dt2 );
            }
            else
            {
                uniformCR( px, p0.x, p1.x, p2.x, p3.x, tension );
                uniformCR( py, p0.y, p1.y, p2.y, p3.y, tension );
                uniformCR( pz, p0.z, p1.z, p2.z, p3.z, tension );
            }
            return V3( evalPoly( px, w ), evalPoly( py, w ), evalPoly( pz, w ) );
        }
        static void hermite( double* out, double x0, double x1, double t0, double t1 )
        {
            out[0] = x0; out[1] = t0;
            out[2] = -3 * x0 + 3 * x1 - 2 * t0 - t1;
            out[3] = 2 * x0 - 2 * x1 + t0 + t1;
        }
        static void uniformCR( double* out, double x0, double x1, double x2, double x3, double tension )
        {
            hermite( out, x1, x2, tension * ( x2 - x0 ), tension * ( x3 - x1 ) );
        }
        static void nonuniformCR( double* out, double x0, double x1, double x2, double x3, double dt0, double dt1, double dt2 )
        {
            double t1 = ( x1 - x0 ) / dt0 - ( x2 - x0 ) / ( dt0 + dt1 ) + ( x2 - x1 ) / dt1;
            double t2 = ( x2 - x1 ) / dt1 - ( x3 - x1 ) / ( dt1 + dt2 ) + ( x3 - x2 ) / dt2;
            t1 *= dt1; t2 *= dt1;
            hermite( out, x1, x2, t1, t2 );
        }
        static double evalPoly( const double* c, double t ) { return c[0] + t * ( c[1] + t * ( c[2] + t * c[3] ) ); }

        const std::vector<double>& getLengths( int divisions = -1 ) const
        {
            if ( divisions < 0 ) divisions = arcLengthDivisions;
            if ( ! cacheArcLengths.empty() && (int)cacheArcLengths.size() == divisions + 1 ) return cacheArcLengths;
            cacheArcLengths.assign( 1, 0.0 );
            V3 last = getPoint( 0 );
            double sum = 0;
            for ( int p = 1; p <= divisions; ++p )
            {
                V3 cur = getPoint( (double)p / divisions );
                sum += cur.distanceTo( last );
                cacheArcLengths.push_back( sum );
                last = cur;
            }
            return cacheArcLengths;
        }
        double getLength() const { const std::vector<double>& l = getLengths(); return l.back(); }
        double getUtoTmapping( double u, double distance = -1.0 ) const
        {
            const std::vector<double>& L = getLengths();
            const int n = (int)L.size();
            const double target = ( distance >= 0 ) ? distance : u * L[(size_t)( n - 1 )];
            int lo = 0, hi = n - 1;
            while ( lo <= hi )
            {
                const int i = (int)std::floor( lo + ( hi - lo ) / 2 );
                const double c = L[(size_t)i] - target;
                if ( c < 0 ) lo = i + 1;
                else if ( c > 0 ) hi = i - 1;
                else { hi = i; break; }
            }
            const int i = hi;
            if ( L[(size_t)i] == target ) return (double)i / ( n - 1 );
            const double before = L[(size_t)i], after = L[(size_t)( i + 1 )];
            return ( (double)i + ( target - before ) / ( after - before ) ) / ( n - 1 );
        }
        V3 getPointAt( double u ) const { return getPoint( getUtoTmapping( u ) ); }
        V3 getTangent( double t ) const
        {
            const double delta = 0.0001;
            const double t1 = dmax( 0.0, t - delta ), t2 = dmin( 1.0, t + delta );
            const V3 a = getPoint( t1 ), b = getPoint( t2 );
            V3 out;
            out.copy( b ).sub( a ).normalize();
            return out;
        }
        V3 getTangentAt( double u ) const { return getTangent( getUtoTmapping( u ) ); }
        void computeFrenetFrames( int segments, bool closed, std::vector<V3>& tangents,
                                  std::vector<V3>& normals, std::vector<V3>& binormals ) const
        {
            V3 normal, vec; Mat4 mat;
            tangents.resize( (size_t)segments + 1 );
            for ( int i = 0; i <= segments; ++i ) tangents[(size_t)i] = getTangentAt( (double)i / segments );
            normals.assign( (size_t)segments + 1, V3() );
            binormals.assign( (size_t)segments + 1, V3() );
            double minVal = std::numeric_limits<double>::max();
            const double tx = std::fabs( tangents[0].x ), ty = std::fabs( tangents[0].y ), tz = std::fabs( tangents[0].z );
            if ( tx <= minVal ) { minVal = tx; normal.set( 1, 0, 0 ); }
            if ( ty <= minVal ) { minVal = ty; normal.set( 0, 1, 0 ); }
            if ( tz <= minVal ) normal.set( 0, 0, 1 );
            vec.crossVectors( tangents[0], normal ).normalize();
            normals[0].crossVectors( tangents[0], vec );
            binormals[0].crossVectors( tangents[0], normals[0] );
            for ( int i = 1; i <= segments; ++i )
            {
                normals[(size_t)i] = normals[(size_t)i - 1].clone();
                binormals[(size_t)i] = binormals[(size_t)i - 1].clone();
                vec.crossVectors( tangents[(size_t)i - 1], tangents[(size_t)i] );
                if ( vec.length() > 2.220446049250313e-16 )
                {
                    vec.normalize();
                    const double theta = std::acos( dmax( -1.0, dmin( 1.0, tangents[(size_t)i - 1].dot( tangents[(size_t)i] ) ) ) );
                    mat.makeRotationAxis( vec, theta );
                    V3& n = normals[(size_t)i];
                    const double x = n.x, y = n.y, z = n.z;
                    const double* e = mat.e;
                    n.x = e[0]*x + e[4]*y + e[8]*z + e[12];
                    n.y = e[1]*x + e[5]*y + e[9]*z + e[13];
                    n.z = e[2]*x + e[6]*y + e[10]*z + e[14];
                }
                binormals[(size_t)i].crossVectors( tangents[(size_t)i], normals[(size_t)i] );
            }
            if ( closed )
            {
                double theta = std::acos( dmax( -1.0, dmin( 1.0, normals[0].dot( normals[(size_t)segments] ) ) ) ) / segments;
                vec.crossVectors( normals[0], normals[(size_t)segments] );
                if ( tangents[0].dot( vec ) > 0 ) theta = -theta;
                for ( int i = 1; i <= segments; ++i )
                {
                    mat.makeRotationAxis( tangents[(size_t)i], theta * i );
                    V3& n = normals[(size_t)i];
                    const double x = n.x, y = n.y, z = n.z;
                    const double* e = mat.e;
                    n.x = e[0]*x + e[4]*y + e[8]*z + e[12];
                    n.y = e[1]*x + e[5]*y + e[9]*z + e[13];
                    n.z = e[2]*x + e[6]*y + e[10]*z + e[14];
                    binormals[(size_t)i].crossVectors( tangents[(size_t)i], normals[(size_t)i] );
                }
            }
        }
    };


    // ---------------------------------------------------------------- parametric primitives
    inline void finishGeometry( Geometry& g )
    {
        g.hasNrm = true; g.hasUv = true;
    }

    inline Geometry PlaneGeometry( double width = 1, double height = 1, int widthSegments = 1, int heightSegments = 1 )
    {
        Geometry g;
        const double hw = width / 2, hh = height / 2;
        const int gx = widthSegments, gy = heightSegments;
        const int gx1 = gx + 1, gy1 = gy + 1;
        const double sw = width / gx, sh = height / gy;
        for ( int iy = 0; iy < gy1; ++iy )
        {
            const double y = iy * sh - hh;
            for ( int ix = 0; ix < gx1; ++ix )
            {
                g.addPos( ix * sw - hw, -y, 0 );
                g.addNrm( 0, 0, 1 );
                g.addUV( (double)ix / gx, 1.0 - (double)iy / gy );
            }
        }
        for ( int iy = 0; iy < gy; ++iy )
            for ( int ix = 0; ix < gx; ++ix )
            {
                const uint32_t a = (uint32_t)( ix + gx1 * iy ), b = (uint32_t)( ix + gx1 * ( iy + 1 ) );
                const uint32_t c = (uint32_t)( ( ix + 1 ) + gx1 * ( iy + 1 ) ), d = (uint32_t)( ( ix + 1 ) + gx1 * iy );
                g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d );
                g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d );
            }
        finishGeometry( g );
        return g;
    }

    inline Geometry BoxGeometry( double width = 1, double height = 1, double depth = 1,
                                 int widthSegments = 1, int heightSegments = 1, int depthSegments = 1 )
    {
        Geometry g;
        int numberOfVertices = 0;
        auto plane = [&]( int u, int v, int w, double udir, double vdir, double pw, double ph, double pd, int gx, int gy )
        {
            const double sw = pw / gx, sh = ph / gy, hw = pw / 2, hh = ph / 2, hd = pd / 2;
            const int gx1 = gx + 1, gy1 = gy + 1;
            const int count = gx1 * gy1;
            for ( int iy = 0; iy < gy1; ++iy )
            {
                const double y = iy * sh - hh;
                for ( int ix = 0; ix < gx1; ++ix )
                {
                    const double x = ix * sw - hw;
                    double vec[3] = { 0, 0, 0 };
                    vec[u] = x * udir; vec[v] = y * vdir; vec[w] = hd;
                    g.addPos( vec[0], vec[1], vec[2] );
                    vec[0] = 0; vec[1] = 0; vec[2] = 0;
                    vec[u] = 0; vec[v] = 0; vec[w] = pd > 0 ? 1.0 : -1.0;
                    g.addNrm( vec[0], vec[1], vec[2] );
                    g.addUV( (double)ix / gx, 1.0 - (double)iy / gy );
                }
            }
            for ( int iy = 0; iy < gy; ++iy )
                for ( int ix = 0; ix < gx; ++ix )
                {
                    const uint32_t n = (uint32_t)numberOfVertices;
                    const uint32_t a = n + (uint32_t)( ix + gx1 * iy ), b = n + (uint32_t)( ix + gx1 * ( iy + 1 ) );
                    const uint32_t c = n + (uint32_t)( ( ix + 1 ) + gx1 * ( iy + 1 ) ), d = n + (uint32_t)( ( ix + 1 ) + gx1 * iy );
                    g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d );
                    g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d );
                }
            numberOfVertices += count;
        };
        plane( 2, 1, 0, -1, -1, depth, height, width, depthSegments, heightSegments );
        plane( 2, 1, 0, 1, -1, depth, height, -width, depthSegments, heightSegments );
        plane( 0, 2, 1, 1, 1, width, depth, height, widthSegments, depthSegments );
        plane( 0, 2, 1, 1, -1, width, depth, -height, widthSegments, depthSegments );
        plane( 0, 1, 2, 1, -1, width, height, depth, widthSegments, heightSegments );
        plane( 0, 1, 2, -1, -1, width, height, -depth, widthSegments, heightSegments );
        finishGeometry( g );
        return g;
    }

    inline Geometry SphereGeometry( double radius = 1, int widthSegments = 32, int heightSegments = 16,
                                    double phiStart = 0, double phiLength = TAU, double thetaStart = 0, double thetaLength = PI )
    {
        Geometry g;
        widthSegments = (int)dmax( 3.0, (double)widthSegments );
        heightSegments = (int)dmax( 2.0, (double)heightSegments );
        const double thetaEnd = dmin( thetaStart + thetaLength, PI );
        int index = 0;
        std::vector<std::vector<int>> grid;
        for ( int iy = 0; iy <= heightSegments; ++iy )
        {
            std::vector<int> row; const double v = (double)iy / heightSegments;
            double uOffset = 0;
            if ( iy == 0 && thetaStart == 0 ) uOffset = 0.5 / widthSegments;
            else if ( iy == heightSegments && thetaEnd == PI ) uOffset = -0.5 / widthSegments;
            for ( int ix = 0; ix <= widthSegments; ++ix )
            {
                const double u = (double)ix / widthSegments;
                const double st = std::sin( thetaStart + v * thetaLength );
                V3 v3;
                v3.set( -radius * std::cos( phiStart + u * phiLength ) * st,
                        radius * std::cos( thetaStart + v * thetaLength ),
                        radius * std::sin( phiStart + u * phiLength ) * st );
                g.addPos( v3.x, v3.y, v3.z );
                v3.normalize();
                g.addNrm( v3.x, v3.y, v3.z );
                g.addUV( u + uOffset, 1.0 - v );
                row.push_back( index++ );
            }
            grid.push_back( row );
        }
        for ( int iy = 0; iy < heightSegments; ++iy )
            for ( int ix = 0; ix < widthSegments; ++ix )
            {
                const uint32_t a = (uint32_t)grid[(size_t)iy][(size_t)ix + 1], b = (uint32_t)grid[(size_t)iy][(size_t)ix];
                const uint32_t c = (uint32_t)grid[(size_t)iy + 1][(size_t)ix], d = (uint32_t)grid[(size_t)iy + 1][(size_t)ix + 1];
                if ( iy != 0 || thetaStart > 0 ) { g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d ); }
                if ( iy != heightSegments - 1 || thetaEnd < PI ) { g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d ); }
            }
        finishGeometry( g );
        return g;
    }

    inline Geometry CylinderGeometry( double radiusTop = 1, double radiusBottom = 1, double height = 1,
                                      int radialSegments = 32, int heightSegments = 1, bool openEnded = false,
                                      double thetaStart = 0, double thetaLength = TAU )
    {
        Geometry g;
        double index = 0;
        std::vector<std::vector<int>> indexArray;
        const double halfHeight = height / 2;
        {
            const double slope = ( radiusBottom - radiusTop ) / height;
            for ( int y = 0; y <= heightSegments; ++y )
            {
                std::vector<int> row; const double v = (double)y / heightSegments;
                const double radius = v * ( radiusBottom - radiusTop ) + radiusTop;
                for ( int x = 0; x <= radialSegments; ++x )
                {
                    const double u = (double)x / radialSegments, theta = u * thetaLength + thetaStart;
                    const double s = std::sin( theta ), c = std::cos( theta );
                    g.addPos( radius * s, -v * height + halfHeight, radius * c );
                    V3 n; n.set( s, slope, c ).normalize();
                    g.addNrm( n.x, n.y, n.z );
                    g.addUV( u, 1.0 - v );
                    row.push_back( (int)index++ );
                }
                indexArray.push_back( row );
            }
            for ( int x = 0; x < radialSegments; ++x )
                for ( int y = 0; y < heightSegments; ++y )
                {
                    const uint32_t a = (uint32_t)indexArray[(size_t)y][(size_t)x], b = (uint32_t)indexArray[(size_t)y + 1][(size_t)x];
                    const uint32_t c = (uint32_t)indexArray[(size_t)y + 1][(size_t)x + 1], d = (uint32_t)indexArray[(size_t)y][(size_t)x + 1];
                    if ( radiusTop > 0 || y != 0 ) { g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d ); }
                    if ( radiusBottom > 0 || y != heightSegments - 1 ) { g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d ); }
                }
        }
        auto cap = [&]( bool top )
        {
            const int centerStart = (int)index;
            const double radius = top ? radiusTop : radiusBottom;
            const double sign = top ? 1.0 : -1.0;
            for ( int x = 1; x <= radialSegments; ++x )
            {
                g.addPos( 0, halfHeight * sign, 0 );
                g.addNrm( 0, sign, 0 );
                g.addUV( 0.5, 0.5 );
                index++;
            }
            const int centerEnd = (int)index;
            for ( int x = 0; x <= radialSegments; ++x )
            {
                const double u = (double)x / radialSegments, theta = u * thetaLength + thetaStart;
                const double c = std::cos( theta ), s = std::sin( theta );
                g.addPos( radius * s, halfHeight * sign, radius * c );
                g.addNrm( 0, sign, 0 );
                g.addUV( ( c * 0.5 ) + 0.5, ( s * 0.5 * sign ) + 0.5 );
                index++;
            }
            for ( int x = 0; x < radialSegments; ++x )
            {
                const uint32_t c = (uint32_t)( centerStart + x ), i = (uint32_t)( centerEnd + x );
                if ( top ) { g.index.push_back( i ); g.index.push_back( i + 1 ); g.index.push_back( c ); }
                else { g.index.push_back( i + 1 ); g.index.push_back( i ); g.index.push_back( c ); }
            }
        };
        if ( ! openEnded )
        {
            if ( radiusTop > 0 ) cap( true );
            if ( radiusBottom > 0 ) cap( false );
        }
        finishGeometry( g );
        return g;
    }

    inline Geometry ConeGeometry( double radius = 1, double height = 1, int radialSegments = 32,
                                  int heightSegments = 1, bool openEnded = false,
                                  double thetaStart = 0, double thetaLength = TAU )
    {
        return CylinderGeometry( 0, radius, height, radialSegments, heightSegments, openEnded, thetaStart, thetaLength );
    }

    inline Geometry CircleGeometry( double radius = 1, int segments = 32, double thetaStart = 0, double thetaLength = TAU )
    {
        Geometry g;
        if ( segments < 3 ) segments = 3;
        g.addPos( 0, 0, 0 ); g.addNrm( 0, 0, 1 ); g.addUV( 0.5, 0.5 );
        for ( int s = 0; s <= segments; ++s )
        {
            const double a = thetaStart + (double)s / segments * thetaLength;
            const double x = radius * std::cos( a ), y = radius * std::sin( a );
            g.addPos( x, y, 0 );
            g.addNrm( 0, 0, 1 );
            g.addUV( ( x / radius + 1 ) / 2, ( y / radius + 1 ) / 2 );
        }
        for ( int i = 1; i <= segments; ++i ) { g.index.push_back( (uint32_t)i ); g.index.push_back( (uint32_t)i + 1 ); g.index.push_back( 0 ); }
        finishGeometry( g );
        return g;
    }

    inline Geometry TorusGeometry( double radius = 1, double tube = 0.4, int radialSegments = 12,
                                   int tubularSegments = 48, double arc = TAU,
                                   double thetaStart = 0, double thetaLength = TAU )
    {
        Geometry g;
        for ( int j = 0; j <= radialSegments; ++j )
        {
            const double v = thetaStart + ( (double)j / radialSegments ) * thetaLength;
            for ( int i = 0; i <= tubularSegments; ++i )
            {
                const double u = (double)i / tubularSegments * arc;
                V3 p, c;
                p.set( ( radius + tube * std::cos( v ) ) * std::cos( u ),
                       ( radius + tube * std::cos( v ) ) * std::sin( u ),
                       tube * std::sin( v ) );
                g.addPos( p.x, p.y, p.z );
                c.set( radius * std::cos( u ), radius * std::sin( u ), 0 );
                p.sub( c ).normalize();
                g.addNrm( p.x, p.y, p.z );
                g.addUV( (double)i / tubularSegments, (double)j / radialSegments );
            }
        }
        for ( int j = 1; j <= radialSegments; ++j )
            for ( int i = 1; i <= tubularSegments; ++i )
            {
                const uint32_t t1 = (uint32_t)( tubularSegments + 1 );
                const uint32_t a = t1 * (uint32_t)j + (uint32_t)i - 1, b = t1 * (uint32_t)( j - 1 ) + (uint32_t)i - 1;
                const uint32_t c = t1 * (uint32_t)( j - 1 ) + (uint32_t)i, d = t1 * (uint32_t)j + (uint32_t)i;
                g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d );
                g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d );
            }
        finishGeometry( g );
        return g;
    }

    inline Geometry LatheGeometry( const std::vector<V2>& points, int segments = 12,
                                   double phiStart = 0, double phiLength = TAU )
    {
        Geometry g;
        phiLength = dmax( 0.0, dmin( TAU, phiLength ) );
        const double inv = 1.0 / segments;
        const int n = (int)points.size();
        std::vector<double> initNormals;
        V3 normal, cur, prev;
        for ( int j = 0; j <= n - 1; ++j )
        {
            if ( j == 0 )
            {
                const double dx = points[1].x - points[0].x, dy = points[1].y - points[0].y;
                normal.set( dy, -dx, 0 );
                prev.copy( normal );
                normal.normalize();
                initNormals.push_back( normal.x ); initNormals.push_back( normal.y ); initNormals.push_back( normal.z );
            }
            else if ( j == n - 1 )
            {
                initNormals.push_back( prev.x ); initNormals.push_back( prev.y ); initNormals.push_back( prev.z );
            }
            else
            {
                const double dx = points[(size_t)j + 1].x - points[(size_t)j].x, dy = points[(size_t)j + 1].y - points[(size_t)j].y;
                normal.set( dy, -dx, 0 );
                cur.copy( normal );
                normal.add( prev ).normalize();
                initNormals.push_back( normal.x ); initNormals.push_back( normal.y ); initNormals.push_back( normal.z );
                prev.copy( cur );
            }
        }
        for ( int i = 0; i <= segments; ++i )
        {
            const double phi = phiStart + i * inv * phiLength;
            const double s = std::sin( phi ), c = std::cos( phi );
            for ( int j = 0; j <= n - 1; ++j )
            {
                g.addPos( points[(size_t)j].x * s, points[(size_t)j].y, points[(size_t)j].x * c );
                g.addUV( (double)i / segments, (double)j / ( n - 1 ) );
                g.addNrm( initNormals[(size_t)j * 3] * s, initNormals[(size_t)j * 3 + 1], initNormals[(size_t)j * 3] * c );
            }
        }
        for ( int i = 0; i < segments; ++i )
            for ( int j = 0; j < n - 1; ++j )
            {
                const uint32_t base = (uint32_t)( j + i * n );
                const uint32_t a = base, b = base + (uint32_t)n, c = base + (uint32_t)n + 1, d = base + 1;
                g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d );
                g.index.push_back( c ); g.index.push_back( d ); g.index.push_back( b );
            }
        g.hasNrm = true; g.hasUv = true;
        return g;
    }

    inline Geometry TubeGeometry( const CatmullRomCurve3& path, int tubularSegments = 64, double radius = 1,
                                  int radialSegments = 8, bool closed = false )
    {
        Geometry g;
        std::vector<V3> tangents, normals, binormals;
        path.computeFrenetFrames( tubularSegments, closed, tangents, normals, binormals );
        auto segment = [&]( int i )
        {
            const V3 P = path.getPointAt( (double)i / tubularSegments );
            const V3 N = normals[(size_t)i], B = binormals[(size_t)i];
            for ( int j = 0; j <= radialSegments; ++j )
            {
                const double v = (double)j / radialSegments * PI * 2;
                const double s = std::sin( v ), c = -std::cos( v );
                V3 n; n.set( c * N.x + s * B.x, c * N.y + s * B.y, c * N.z + s * B.z ).normalize();
                g.addNrm( n.x, n.y, n.z );
                V3 v3; v3.copy( P ).addScaledVector( n, radius );
                g.addPos( v3.x, v3.y, v3.z );
            }
        };
        for ( int i = 0; i < tubularSegments; ++i ) segment( i );
        segment( closed ? 0 : tubularSegments );
        for ( int i = 0; i <= tubularSegments; ++i )
            for ( int j = 0; j <= radialSegments; ++j ) g.addUV( (double)i / tubularSegments, (double)j / radialSegments );
        for ( int j = 1; j <= tubularSegments; ++j )
            for ( int i = 1; i <= radialSegments; ++i )
            {
                const uint32_t r1 = (uint32_t)( radialSegments + 1 );
                const uint32_t a = r1 * (uint32_t)( j - 1 ) + (uint32_t)( i - 1 ), b = r1 * (uint32_t)j + (uint32_t)( i - 1 );
                const uint32_t c = r1 * (uint32_t)j + (uint32_t)i, d = r1 * (uint32_t)( j - 1 ) + (uint32_t)i;
                g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d );
                g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d );
            }
        return g;
    }

    inline double arcUv( const V3& faceDir, const V3& normal, int uvAxis, int projectionAxis, double radius, double sideLength )
    {
        const double totArc = 2 * PI * radius / 4;
        const double center = dmax( sideLength - 2 * radius, 0.0 );
        const double halfArc = PI / 4;
        V3 n = normal;
        ( &n.x )[projectionAxis] = 0;
        n.normalize();
        const double arcUvRatio = 0.5 * totArc / ( totArc + center );
        const double arcAngleRatio = 1.0 - ( n.angleTo( faceDir ) / halfArc );
        if ( MSign( ( &n.x )[uvAxis] ) == 1.0 ) return arcAngleRatio * arcUvRatio;
        const double lenUv = center / ( totArc + center );
        return lenUv + arcUvRatio + arcUvRatio * ( 1.0 - arcAngleRatio );
    }
    inline Geometry RoundedBoxGeometry( double width = 1, double height = 1, double depth = 1,
                                        int segments = 2, double radius = 0.1 )
    {
        int segs = segments * 2 + 1;
        radius = dmin( dmin( width / 2, height / 2 ), dmin( depth / 2, radius ) );
        Geometry g = BoxGeometry( 1, 1, 1, segs, segs, segs );
        {
            Geometry flat = g.toNonIndexed();
            g.clearIndex();
            g.pos = flat.pos; g.nrm = flat.nrm; g.uv = flat.uv;
            g.hasNrm = true; g.hasUv = true;
        }
        if ( segs == 1 ) return g;
        V3 box3( width, height, depth );
        box3.divideScalar( 2 ).subScalar( radius );
        const size_t perFace = g.pos.size() / 3 / 6;
        const double halfSeg = 0.5 / segs;
        for ( size_t i = 0, j = 0; i < g.pos.size() / 3; ++i, j += 3 )
        {
            V3 position( g.pos[j], g.pos[j + 1], g.pos[j + 2] );
            V3 normal = position;
            normal.x -= MSign( normal.x ) * halfSeg;
            normal.y -= MSign( normal.y ) * halfSeg;
            normal.z -= MSign( normal.z ) * halfSeg;
            normal.normalize();
            g.pos[j] = (float)( box3.x * MSign( position.x ) + normal.x * radius );
            g.pos[j + 1] = (float)( box3.y * MSign( position.y ) + normal.y * radius );
            g.pos[j + 2] = (float)( box3.z * MSign( position.z ) + normal.z * radius );
            g.nrm[j] = (float)normal.x; g.nrm[j + 1] = (float)normal.y; g.nrm[j + 2] = (float)normal.z;
            const size_t k = i * 2;
            V3 faceDir;
            switch ( (int)std::floor( (double)i / (double)perFace ) )
            {
            case 0: faceDir.set( 1, 0, 0 );
                g.uv[k] = (float)arcUv( faceDir, normal, 2, 1, radius, depth );
                g.uv[k + 1] = (float)( 1.0 - arcUv( faceDir, normal, 1, 2, radius, height ) ); break;
            case 1: faceDir.set( -1, 0, 0 );
                g.uv[k] = (float)( 1.0 - arcUv( faceDir, normal, 2, 1, radius, depth ) );
                g.uv[k + 1] = (float)( 1.0 - arcUv( faceDir, normal, 1, 2, radius, height ) ); break;
            case 2: faceDir.set( 0, 1, 0 );
                g.uv[k] = (float)( 1.0 - arcUv( faceDir, normal, 0, 2, radius, width ) );
                g.uv[k + 1] = (float)arcUv( faceDir, normal, 2, 0, radius, depth ); break;
            case 3: faceDir.set( 0, -1, 0 );
                g.uv[k] = (float)( 1.0 - arcUv( faceDir, normal, 0, 2, radius, width ) );
                g.uv[k + 1] = (float)( 1.0 - arcUv( faceDir, normal, 2, 0, radius, depth ) ); break;
            case 4: faceDir.set( 0, 0, 1 );
                g.uv[k] = (float)( 1.0 - arcUv( faceDir, normal, 0, 1, radius, width ) );
                g.uv[k + 1] = (float)( 1.0 - arcUv( faceDir, normal, 1, 0, radius, height ) ); break;
            default: faceDir.set( 0, 0, -1 );
                g.uv[k] = (float)arcUv( faceDir, normal, 0, 1, radius, width );
                g.uv[k + 1] = (float)( 1.0 - arcUv( faceDir, normal, 1, 0, radius, height ) ); break;
            }
        }
        return g;
    }


    // ---------------------------------------------------------------- GeoKit
    // Prepared-geometry options: color / roughness / metalness / pattern id / animation weight.
    struct Opts
    {
        bool hasColor = false;
        Color color;
        double rough = 0.5, metal = 0, pattern = 0, anim = 0;
    };
    inline Opts O() { return Opts(); }
    inline Opts OR( double rough ) { Opts o; o.rough = rough; return o; }
    inline Opts OC( uint32_t hex, double rough = 0.5, double metal = 0, double pattern = 0, double anim = 0 )
    {
        Opts o; o.hasColor = true; o.color = C( hex ); o.rough = rough; o.metal = metal; o.pattern = pattern; o.anim = anim; return o;
    }

    // GeoKit.prepare(): normalize to position / normal / uv / color / aux, then transform.
    inline Geometry prepare( const Geometry& input, const Opts& opts = Opts() )
    {
        Geometry geo = input;
        const int n = geo.vcount();
        if ( ! geo.indexed() )
        {
            geo.index.resize( (size_t)n );
            for ( int i = 0; i < n; ++i ) geo.index[(size_t)i] = (uint32_t)i;
        }
        if ( ! geo.hasNrm ) geo.computeVertexNormals();
        if ( ! geo.hasUv ) { geo.uv.assign( (size_t)n * 2, 0.0f ); geo.hasUv = true; }
        if ( ! geo.hasCol )
        {
            const Color c = opts.hasColor ? opts.color : C( 0xffffff );
            geo.col.resize( (size_t)n * 3 );
            for ( int i = 0; i < n; ++i )
            {
                geo.col[(size_t)i * 3] = (float)c.r; geo.col[(size_t)i * 3 + 1] = (float)c.g; geo.col[(size_t)i * 3 + 2] = (float)c.b;
            }
            geo.hasCol = true;
        }
        if ( ! geo.hasAux )
        {
            geo.aux.resize( (size_t)n * 4 );
            for ( int i = 0; i < n; ++i )
            {
                geo.aux[(size_t)i * 4] = (float)opts.rough; geo.aux[(size_t)i * 4 + 1] = (float)opts.metal;
                geo.aux[(size_t)i * 4 + 2] = (float)opts.pattern; geo.aux[(size_t)i * 4 + 3] = (float)opts.anim;
            }
            geo.hasAux = true;
        }
        return geo;
    }

    inline Mat4 mat4( double x = 0, double y = 0, double z = 0 )
    {
        Euler e( 0, 0, 0, 0 );
        Quat q; q.setFromEuler( e );
        Mat4 m; m.compose( V3( x, y, z ), q, V3( 1, 1, 1 ) );
        return m;
    }
    inline Mat4 mat4( double x, double y, double z, double rx, double ry, double rz )
    {
        Euler e( rx, ry, rz, 0 );
        Quat q; q.setFromEuler( e );
        Mat4 m; m.compose( V3( x, y, z ), q, V3( 1, 1, 1 ) );
        return m;
    }
    inline Mat4 mat4( double x, double y, double z, double rx, double ry, double rz, double sx, double sy, double sz )
    {
        Euler e( rx, ry, rz, 0 );
        Quat q; q.setFromEuler( e );
        Mat4 m; m.compose( V3( x, y, z ), q, V3( sx, sy, sz ) );
        return m;
    }
    inline Mat4 mat4( double x, double y, double z, double rx, double ry, double rz, double sx, double sy, double sz, int order )
    {
        Euler e( rx, ry, rz, order );
        Quat q; q.setFromEuler( e );
        Mat4 m; m.compose( V3( x, y, z ), q, V3( sx, sy, sz ) );
        return m;
    }
    inline Mat4 alignY( const V3& pos, const V3& dir, double roll = 0 )
    {
        V3 d = dir.clone().normalize();
        Quat q; q.setFromUnitVectors( V3( 0, 1, 0 ), d );
        if ( roll != 0 )
        {
            Quat r; r.setFromAxisAngle( V3( 0, 1, 0 ), roll );
            q.multiply( r );
        }
        Mat4 m; m.compose( pos, q, V3( 1, 1, 1 ) );
        return m;
    }

    // Box with UVs in metres (GeoKit.box).
    inline Geometry box( double w, double h, double d )
    {
        Geometry g = BoxGeometry( w, h, d );
        const double dims[6][2] = { { d, h }, { d, h }, { w, d }, { w, d }, { w, h }, { w, h } };
        for ( int f = 0; f < 6; ++f )
            for ( int i = 0; i < 4; ++i )
            {
                const size_t k = (size_t)( f * 4 + i );
                g.uv[k * 2] = (float)( (double)g.uv[k * 2] * dims[f][0] );
                g.uv[k * 2 + 1] = (float)( (double)g.uv[k * 2 + 1] * dims[f][1] );
            }
        return g;
    }
    inline Geometry roundedBox( double w, double h, double d, double radius = 0.02, int segments = 2 )
    {
        const double r = dmin( radius, dmin( dmin( w / 2 - 1e-4, h / 2 - 1e-4 ), d / 2 - 1e-4 ) );
        Geometry g = RoundedBoxGeometry( w, h, d, segments, r );
        const double us = dmax( w, d );
        for ( size_t i = 0; i < g.uv.size() / 2; ++i )
        {
            g.uv[i * 2] = (float)( (double)g.uv[i * 2] * us );
            g.uv[i * 2 + 1] = (float)( (double)g.uv[i * 2 + 1] * h );
        }
        return g;
    }
    inline Geometry cylinder( double rTop, double rBottom, double h, int radial = 12, int heightSegs = 1,
                              bool open = false, double thetaStart = 0, double thetaLength = TAU )
    {
        Geometry g = CylinderGeometry( rTop, rBottom, h, radial, heightSegs, open, thetaStart, thetaLength );
        const double circ = dmax( rTop, rBottom ) * thetaLength;
        for ( size_t i = 0; i < g.uv.size() / 2; ++i )
        {
            g.uv[i * 2] = (float)( (double)g.uv[i * 2] * circ );
            g.uv[i * 2 + 1] = (float)( (double)g.uv[i * 2 + 1] * h );
        }
        return g;
    }
    inline Geometry rod( const V3& a, const V3& b, double radius, int radial = 8, double rEnd = -1.0 )
    {
        if ( rEnd < 0 ) rEnd = radius;
        V3 dir; dir.subVectors( b, a );
        const double len = dir.length();
        Geometry g = cylinder( rEnd, radius, len, radial, 1, false );
        V3 mid; mid.addVectors( a, b ).multiplyScalar( 0.5 );
        g.applyMatrix4( alignY( mid, dir ) );
        return g;
    }
    inline Geometry sphere( double r, int w = 12, int h = 8, double phiStart = 0, double phiLength = TAU,
                            double thetaStart = 0, double thetaLength = PI )
    {
        return SphereGeometry( r, w, h, phiStart, phiLength, thetaStart, thetaLength );
    }
    inline Geometry torus( double R, double r, int radial = 8, int tubular = 24, double arc = TAU )
    {
        Geometry g = TorusGeometry( R, r, radial, tubular, arc );
        for ( size_t i = 0; i < g.uv.size() / 2; ++i )
        {
            g.uv[i * 2] = (float)( (double)g.uv[i * 2] * R * arc );
            g.uv[i * 2 + 1] = (float)( (double)g.uv[i * 2 + 1] * 2.0 * PI * r );
        }
        return g;
    }
    inline Geometry lathe( const std::vector<V2>& profile, int segments = 16 )
    {
        std::vector<V2> pts;
        pts.reserve( profile.size() );
        for ( const V2& p : profile ) pts.push_back( V2( dmax( 0.0, p.x ), p.y ) );
        return LatheGeometry( pts, segments );
    }
    inline Geometry tube( const std::vector<V3>& points, double radius, int tubular = 32, int radial = 6,
                          bool closed = false, double tension = 0.5 )
    {
        CatmullRomCurve3 curve( points, closed, 2, tension ); // curveType "catmullrom" = uniform
        Geometry g = TubeGeometry( curve, tubular, radius, radial, closed );
        const double len = curve.getLength();
        for ( size_t i = 0; i < g.uv.size() / 2; ++i ) g.uv[i * 2] = (float)( (double)g.uv[i * 2] * len );
        return g;
    }

    typedef std::function<std::array<double,2>( const V3&, int, int, double, double )> UvFn;
    inline Geometry gridSurfaceImpl( const std::vector<std::vector<V3>>& rows, bool flip, const UvFn& uvFn, bool closeJ )
    {
        const int ni = (int)rows.size(), nj = (int)rows[0].size();
        std::vector<double> posD( (size_t)ni * nj * 3 ), uvsD( (size_t)ni * nj * 2 );
        double u = 0;
        for ( int i = 0; i < ni; ++i )
        {
            if ( i > 0 ) u += rows[(size_t)i][0].distanceTo( rows[(size_t)i - 1][0] );
            double v = 0;
            for ( int j = 0; j < nj; ++j )
            {
                const V3& p = rows[(size_t)i][(size_t)j];
                if ( j > 0 ) v += p.distanceTo( rows[(size_t)i][(size_t)j - 1] );
                const size_t k = (size_t)( i * nj + j );
                posD[k * 3] = p.x; posD[k * 3 + 1] = p.y; posD[k * 3 + 2] = p.z;
                if ( uvFn )
                {
                    const std::array<double,2> t = uvFn( p, i, j, u, v );
                    uvsD[k * 2] = t[0]; uvsD[k * 2 + 1] = t[1];
                }
                else { uvsD[k * 2] = u; uvsD[k * 2 + 1] = v; }
            }
        }
        Geometry g;
        g.pos.resize( posD.size() ); g.uv.resize( uvsD.size() ); g.hasUv = true;
        for ( size_t i = 0; i < posD.size(); ++i ) g.pos[i] = (float)posD[i];
        for ( size_t i = 0; i < uvsD.size(); ++i ) g.uv[i] = (float)uvsD[i];
        const int jmax = closeJ ? nj : nj - 1;
        for ( int i = 0; i < ni - 1; ++i )
            for ( int j = 0; j < jmax; ++j )
            {
                const int j1 = ( j + 1 ) % nj;
                const uint32_t a = (uint32_t)( i * nj + j ), b = (uint32_t)( ( i + 1 ) * nj + j );
                const uint32_t c = (uint32_t)( ( i + 1 ) * nj + j1 ), d = (uint32_t)( i * nj + j1 );
                if ( flip ) { g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( d ); g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d ); }
                else { g.index.push_back( a ); g.index.push_back( d ); g.index.push_back( b ); g.index.push_back( d ); g.index.push_back( c ); g.index.push_back( b ); }
            }
        g.computeVertexNormals();
        return g;
    }
    inline Geometry gridSurface( const std::vector<std::vector<V3>>& rows ) { return gridSurfaceImpl( rows, false, UvFn(), false ); }
    inline Geometry gridSurface( const std::vector<std::vector<V3>>& rows, bool flip ) { return gridSurfaceImpl( rows, flip, UvFn(), false ); }
    inline Geometry gridSurface( const std::vector<std::vector<V3>>& rows, const UvFn& uvFn ) { return gridSurfaceImpl( rows, false, uvFn, false ); }
    inline Geometry gridSurface( const std::vector<std::vector<V3>>& rows, bool flip, const UvFn& uvFn ) { return gridSurfaceImpl( rows, flip, uvFn, false ); }

    inline void orientTowards( Geometry& g, const V3& dir )
    {
        const std::vector<uint32_t>& idx = g.index;
        V3 a, b, c, n, acc;
        for ( size_t i = 0; i < idx.size(); i += 3 )
        {
            a = g.getPos( (int)idx[i] ); b = g.getPos( (int)idx[i + 1] ); c = g.getPos( (int)idx[i + 2] );
            n.subVectors( b, a );
            V3 ca; ca.subVectors( c, a );
            n.cross( ca );
            acc.add( n );
        }
        if ( acc.dot( dir ) < 0 )
        {
            std::vector<uint32_t> arr = idx;
            for ( size_t i = 0; i < arr.size(); i += 3 ) std::swap( arr[i + 1], arr[i + 2] );
            g.setIndex( arr );
        }
    }
    inline void planarUV( Geometry& g, const V3& normal )
    {
        V3 n = normal.clone().normalize();
        V3 t;
        if ( std::fabs( n.y ) > 0.9 ) t.set( 1, 0, 0 );
        else { t.set( 0, 1, 0 ); t.cross( n ); t.normalize(); }
        V3 b; b.crossVectors( n, t );
        g.uv.assign( (size_t)g.vcount() * 2, 0.0f );
        g.hasUv = true;
        for ( int i = 0; i < g.vcount(); ++i )
        {
            const V3 v = g.getPos( i );
            g.uv[(size_t)i * 2] = (float)v.dot( t );
            g.uv[(size_t)i * 2 + 1] = (float)v.dot( b );
        }
    }
    inline Geometry fanCap( const std::vector<V3>& loop, const V3& normalHint )
    {
        V3 c;
        for ( const V3& p : loop ) c.add( p );
        c.divideScalar( (double)loop.size() );
        Geometry g;
        g.addPos( c.x, c.y, c.z );
        for ( const V3& p : loop ) g.addPos( p.x, p.y, p.z );
        for ( size_t i = 0; i < loop.size(); ++i )
        {
            g.index.push_back( 0 ); g.index.push_back( (uint32_t)( 1 + i ) );
            g.index.push_back( (uint32_t)( 1 + ( ( i + 1 ) % loop.size() ) ) );
        }
        orientTowards( g, normalHint );
        g.computeVertexNormals();
        planarUV( g, normalHint );
        return g;
    }

    // Solid panel from a 2D outline with optional holes; map(u, v, side) -> point.
    typedef std::function<V3( double, double, int )> SlabMap;
    struct SlabOpts { bool edges = true, back = true, front = true; };
    inline Geometry slab( const std::vector<V2>& outlineIn, const std::vector<std::vector<V2>>& holesIn,
                          const SlabMap& map, SlabOpts opts = SlabOpts() )
    {
        std::vector<V2> contour = outlineIn;
        std::vector<std::vector<V2>> holeVs = holesIn;
        if ( isClockWise( contour ) ) std::reverse( contour.begin(), contour.end() );
        for ( auto& h : holeVs ) if ( ! isClockWise( h ) ) std::reverse( h.begin(), h.end() );
        const std::vector<std::array<int,3>> tris = triangulateShape( contour, holeVs );
        std::vector<V2> all = contour;
        for ( auto& h : holeVs ) all.insert( all.end(), h.begin(), h.end() );
        std::vector<Geometry> parts;
        auto faceGeo = [&]( int side )
        {
            Geometry g;
            g.hasUv = true;
            for ( const V2& p : all )
            {
                const V3 q = map( p.x, p.y, side );
                g.addPos( q.x, q.y, q.z );
                g.addUV( p.x, p.y );
            }
            for ( const std::array<int,3>& t : tris )
            {
                const V2& a = all[(size_t)t[0]]; const V2& b = all[(size_t)t[1]]; const V2& c = all[(size_t)t[2]];
                if ( std::fabs( ( b.x - a.x ) * ( c.y - a.y ) - ( c.x - a.x ) * ( b.y - a.y ) ) > 1e-10 )
                {
                    g.index.push_back( (uint32_t)t[0] ); g.index.push_back( (uint32_t)t[1] ); g.index.push_back( (uint32_t)t[2] );
                }
            }
            const V2 c0 = contour[0];
            V3 dir; dir.subVectors( map( c0.x, c0.y, side ), map( c0.x, c0.y, 1 - side ) );
            orientTowards( g, dir );
            g.computeVertexNormals();
            dir.normalize();
            for ( int i = 0; i < g.vcount(); ++i )
            {
                const V3 n = g.getNrm( i );
                if ( std::sqrt( n.x * n.x + n.y * n.y + n.z * n.z ) < 0.5 ) g.setNrm( i, dir );
            }
            return g;
        };
        if ( opts.front ) parts.push_back( faceGeo( 0 ) );
        if ( opts.back ) parts.push_back( faceGeo( 1 ) );
        if ( opts.edges )
        {
            Geometry g;
            g.hasUv = true;
            std::vector<std::vector<V2>> loops;
            loops.push_back( contour );
            for ( auto& h : holeVs ) loops.push_back( h );
            V3 a0, a1, b0, b1, n, out;
            for ( const std::vector<V2>& loop : loops )
            {
                double len = 0;
                for ( size_t i = 0; i < loop.size(); ++i )
                {
                    const V2& p = loop[i]; const V2& q = loop[( i + 1 ) % loop.size()];
                    const double el = p.distanceTo( q );
                    if ( el < 1e-6 ) continue;
                    a0 = map( p.x, p.y, 0 ); a1 = map( p.x, p.y, 1 );
                    b0 = map( q.x, q.y, 0 ); b1 = map( q.x, q.y, 1 );
                    const double th = a0.distanceTo( a1 );
                    const uint32_t base = (uint32_t)( g.pos.size() / 3 );
                    g.addPos( a0.x, a0.y, a0.z ); g.addPos( b0.x, b0.y, b0.z );
                    g.addPos( b1.x, b1.y, b1.z ); g.addPos( a1.x, a1.y, a1.z );
                    g.addUV( len, 0 ); g.addUV( len + el, 0 ); g.addUV( len + el, th ); g.addUV( len, th );
                    len += el;
                    const double mx = ( p.x + q.x ) / 2, my = ( p.y + q.y ) / 2;
                    const double ox = ( q.y - p.y ) / el * 0.01, oy = - ( q.x - p.x ) / el * 0.01;
                    out = map( mx + ox, my + oy, 0 ); out.sub( map( mx, my, 0 ) );
                    V3 b0a0; b0a0.subVectors( b0, a0 );
                    V3 a1a0; a1a0.subVectors( a1, a0 );
                    n.crossVectors( b0a0, a1a0 );
                    if ( n.dot( out ) >= 0 )
                    {
                        g.index.push_back( base ); g.index.push_back( base + 1 ); g.index.push_back( base + 2 );
                        g.index.push_back( base ); g.index.push_back( base + 2 ); g.index.push_back( base + 3 );
                    }
                    else
                    {
                        g.index.push_back( base ); g.index.push_back( base + 2 ); g.index.push_back( base + 1 );
                        g.index.push_back( base ); g.index.push_back( base + 3 ); g.index.push_back( base + 2 );
                    }
                }
            }
            if ( ! g.pos.empty() )
            {
                g.computeVertexNormals();
                parts.push_back( g );
            }
        }
        if ( parts.size() == 1 ) return parts[0];
        return mergeGeometries( parts );
    }
    inline Geometry slab( const std::vector<V2>& outline, const SlabMap& map, SlabOpts opts = SlabOpts() )
    {
        return slab( outline, std::vector<std::vector<V2>>(), map, opts );
    }

    inline Geometry loft( const std::vector<std::vector<V3>>& profilesIn, bool closed = false, bool flip = false )
    {
        std::vector<std::vector<V3>> rows = profilesIn;
        if ( closed )
            for ( auto& r : rows ) r.push_back( r[0].clone() );
        Geometry g = gridSurface( rows, flip );
        if ( closed )
        {
            const int nj = (int)rows[0].size();
            const int nr = (int)rows.size();
            V3 a, b;
            for ( int i = 0; i < nr; ++i )
            {
                const int i0 = i * nj, i1 = i * nj + nj - 1;
                a = g.getNrm( i0 ); b = g.getNrm( i1 );
                a.add( b ).normalize();
                g.setNrm( i0, a ); g.setNrm( i1, a );
            }
        }
        return g;
    }

    inline void paintVertices( Geometry& g, const std::function<uint32_t( const V3&, int )>& fn )
    {
        g.col.assign( (size_t)g.vcount() * 3, 0.0f );
        g.hasCol = true;
        for ( int i = 0; i < g.vcount(); ++i )
        {
            const V3 v = g.getPos( i );
            const Color c = C( fn( v, i ) );
            g.col[(size_t)i * 3] = (float)c.r; g.col[(size_t)i * 3 + 1] = (float)c.g; g.col[(size_t)i * 3 + 2] = (float)c.b;
        }
    }
    inline void auxVertices( Geometry& g, const std::function<std::array<double,4>( const V3&, int )>& fn )
    {
        g.aux.assign( (size_t)g.vcount() * 4, 0.0f );
        g.hasAux = true;
        for ( int i = 0; i < g.vcount(); ++i )
        {
            const V3 v = g.getPos( i );
            const std::array<double,4> a = fn( v, i );
            for ( int c = 0; c < 4; ++c ) g.aux[(size_t)i * 4 + c] = (float)a[(size_t)c];
        }
    }

    struct GeoKit
    {
        std::map<std::string, std::vector<Geometry>> buckets;

        void add( const std::string& bucket, const Geometry& geometry, const Opts& opts = Opts() )
        {
            buckets[bucket].push_back( prepare( geometry, opts ) );
        }
        bool merged( const std::string& bucket, Geometry& out ) const
        {
            auto it = buckets.find( bucket );
            if ( it == buckets.end() || it->second.empty() ) return false;
            if ( it->second.size() == 1 ) { out = it->second[0]; return true; }
            out = mergeGeometries( it->second );
            return true;
        }
    };
    inline Geometry mergePrepared( const std::vector<Geometry>& list )
    {
        if ( list.size() == 1 ) return list[0];
        return mergeGeometries( list );
    }
    inline int triangleCount( const Geometry& g )
    {
        return (int)g.index.size() / 3;
    }


    // ---------------------------------------------------------------- HullLines (lines plan)
    inline double sstep( double a, double b, double x )
    {
        const double t = clampD( ( x - a ) / ( b - a ), 0.0, 1.0 );
        return t * t * ( 3.0 - 2.0 * t );
    }
    // Centripetal Catmull-Rom between p1 and p2 (2D)
    inline void catmullRom2( const V2& p0, const V2& p1, const V2& p2, const V2& p3, double u, V2& out )
    {
        const double d01 = dmax( 1e-5, std::sqrt( std::hypot( p1.x - p0.x, p1.y - p0.y ) ) );
        const double d12 = dmax( 1e-5, std::sqrt( std::hypot( p2.x - p1.x, p2.y - p1.y ) ) );
        const double d23 = dmax( 1e-5, std::sqrt( std::hypot( p3.x - p2.x, p3.y - p2.y ) ) );
        const double t0 = 0, t1 = d01, t2 = t1 + d12, t3 = t2 + d23;
        const double t = t1 + ( t2 - t1 ) * u;
        double res[2];
        const double* xs[4] = { &p0.x, &p1.x, &p2.x, &p3.x };
        for ( int c = 0; c < 2; ++c )
        {
            const double x0 = *( c == 0 ? xs[0] : &p0.y );
            const double x1 = *( c == 0 ? xs[1] : &p1.y );
            const double x2 = *( c == 0 ? xs[2] : &p2.y );
            const double x3 = *( c == 0 ? xs[3] : &p3.y );
            const double a1 = ( ( t1 - t ) * x0 + ( t - t0 ) * x1 ) / ( t1 - t0 );
            const double a2 = ( ( t2 - t ) * x1 + ( t - t1 ) * x2 ) / ( t2 - t1 );
            const double a3 = ( ( t3 - t ) * x2 + ( t - t2 ) * x3 ) / ( t3 - t2 );
            const double b1 = ( ( t2 - t ) * a1 + ( t - t0 ) * a2 ) / ( t2 - t0 );
            const double b2 = ( ( t3 - t ) * a2 + ( t - t1 ) * a3 ) / ( t3 - t1 );
            res[c] = ( ( t2 - t ) * b1 + ( t - t1 ) * b2 ) / ( t2 - t1 );
        }
        out.set( res[0], res[1] );
    }

    struct HullSample { V3 position; double area = 0, depth = 0, bottomY = 0; };

    struct HullLines
    {
        // design curves
        double zAft = -3.9, zBow = 4.3, length = 0;
        double deckY = 0.35, shell = 0.07, houseBack = -0.35, houseFront = 1.45;
        // stem
        double stemK = 0.2, stemR = 0.45, stemYF = 0, stemYW = 0, stemYC = 0, stemZC = 0, stemYT = 0;
        // caches
        std::map<std::pair<double,int>, std::vector<double>> sectionCache;
        std::map<int, std::vector<double>> setbackCache;
        // hydrostatics
        double wlStart = 0, wlEnd = 0;
        std::vector<double> beamTable;
        double tableZ0 = 0, tableDz = 0;
        double waterplaneArea = 0, canoeVolume = 0, centerOfFlotationZ = 0;
        V3 centerOfBuoyancy;
        // immersed canoe-body bottom field (Float32Array in JS)
        std::vector<float> fieldBottom;
        int fieldNx = 0, fieldNz = 0;
        double fieldCell = 0.02, fieldX0 = 0, fieldZ0 = 0;

        HullLines()
        {
            length = zBow - zAft;
            const double k = 0.2, R = 0.45;
            const double yF = keelY( 1 ), yTip = sheerY( 1 );
            const double zW = zBow - k * yTip;
            const double q = std::sqrt( 1 + k * k );
            const double yc = yF + R;
            stemK = k; stemR = R; stemYF = yF; stemYW = zW; stemYC = yc;
            stemZC = zW + k * yc - R * q; stemYT = yc - R * k / q;
            analyze();
        }

        double sheerZ( double t ) const { return zAft + length * t; }
        double tAtSheerZ( double z ) const { return clampD( ( z - zAft ) / length, 0.0, 1.0 ); }
        double sheerY( double t ) const
        {
            const double a = dmax( 0.0, 1.0 - t / 0.2 );
            return 0.98 + 0.62 * std::pow( t, 2.2 ) + 0.04 * a * a;
        }
        double sheerX( double t ) const
        {
            if ( t <= 0.42 ) { const double a = 1.0 - t / 0.42; return 1.45 - 0.17 * a * a; }
            const double s = ( t - 0.42 ) / 0.58;
            return 1.45 * ( 1.0 - std::pow( s, 2.6 ) );
        }
        double keelY( double t ) const
        {
            if ( t <= 0.45 ) return -0.23 - 0.22 * std::sin( PI * 0.5 * t / 0.45 );
            return -0.45 + 0.33 * std::pow( sstep( 0.45, 1.0, t ), 1.6 );
        }
        double chineX( double t ) const
        {
            if ( t <= 0.42 ) { const double a = 1.0 - t / 0.42; return 1.26 - 0.1 * a * a; }
            const double s = ( t - 0.42 ) / 0.58;
            return 1.26 * std::pow( dmax( 0.0, 1.0 - std::pow( s, 1.7 ) ), 1.15 );
        }
        double chineY( double t ) const { return lerp( 0.01, -0.045, sstep( 0.0, 0.45, t ) ) + 0.33 * std::pow( sstep( 0.5, 1.0, t ), 1.3 ); }
        double bilgeTangent( double t ) const { return lerp( 0.2, 0.24, sstep( 0.0, 0.4, t ) ) * ( 1.0 - 0.55 * sstep( 0.6, 1.0, t ) ); }
        double bottomConvexity( double t ) const { return lerp( 0.025, 0.012, sstep( 0.55, 0.95, t ) ); }
        double flare( double t ) const { return lerp( -0.012, 0.075, sstep( 0.3, 0.85, t ) ) * ( 1.0 - 0.3 * sstep( 0.9, 1.0, t ) ); }
        double bowBlend( double t ) const { return t > 0.55 ? std::pow( ( t - 0.55 ) / 0.45, 2.0 ) : 0.0; }
        double stemZ( double y ) const
        {
            if ( y >= stemYT ) return stemYW + stemK * y;
            const double dy = y - stemYC;
            return stemZC + std::sqrt( dmax( 0.0, stemR * stemR - dy * dy ) );
        }

        std::array<V2,7> controlPoints( double t ) const
        {
            const V2 K( 0, keelY( t ) );
            const V2 C0( chineX( t ), chineY( t ) );
            const V2 S( sheerX( t ), sheerY( t ) );
            const double bx = C0.x - K.x, by = C0.y - K.y;
            const double lb = std::hypot( bx, by );
            const double dbx = bx / lb, dby = by / lb;
            const double tx = S.x - C0.x, ty = S.y - C0.y;
            const double lt = std::hypot( tx, ty );
            const double dtx = tx / lt, dty = ty / lt;
            const double w = sstep( 0.0, 0.3, C0.x );
            const double r = dmin( bilgeTangent( t ), dmin( 0.3 * lb, 0.3 * lt ) );
            const double convex = bottomConvexity( t ) * lb * w;
            const V2 G( K.x + dbx * lb * 0.5 + dby * convex, K.y + dby * lb * 0.5 - dbx * convex );
            const V2 B1( C0.x - dbx * r, C0.y - dby * r );
            const V2 B2( C0.x + dtx * r, C0.y + dty * r );
            const double psi = std::acos( dmin( 1.0, dmax( -1.0, dbx * dtx + dby * dty ) ) );
            const double mx = dtx - dbx, my = dty - dby;
            const double ml = std::hypot( mx, my );
            const double e = ml > 1e-6 ? r * std::tan( psi / 4 ) / ml : 0.0;
            const V2 Cm( C0.x + mx * e, C0.y + my * e );
            const double fl = flare( t ) * lt * w;
            const V2 M( C0.x + dtx * lt * 0.5 - dty * fl, C0.y + dty * lt * 0.5 + dtx * fl );
            return { K, G, B1, Cm, B2, M, S };
        }

        static constexpr int SPANS[6] = { 4, 4, 3, 3, 8, 10 };
        std::vector<double> sectionPoints( double t, int density = 1 )
        {
            const std::pair<double,int> key( t, density );
            auto it = sectionCache.find( key );
            if ( it != sectionCache.end() ) return it->second;
            const std::array<V2,7> cp = controlPoints( t );
            const int n = 7;
            std::array<V2,9> ext;
            ext[0] = V2( 2 * cp[0].x - cp[1].x, 2 * cp[0].y - cp[1].y );
            for ( int i = 0; i < n; ++i ) ext[(size_t)i + 1] = cp[(size_t)i];
            ext[8] = V2( 2 * cp[n-1].x - cp[n-2].x, 2 * cp[n-1].y - cp[n-2].y );
            int count = 0;
            for ( int s = 0; s < 6; ++s ) count += SPANS[s];
            count = count * density + 1;
            std::vector<double> out( (size_t)count * 2, 0.0 );
            size_t k = 0;
            V2 p;
            for ( int s = 0; s < 6; ++s )
            {
                const int steps = SPANS[s] * density;
                for ( int i = 0; i < steps; ++i )
                {
                    catmullRom2( ext[(size_t)s], ext[(size_t)s + 1], ext[(size_t)s + 2], ext[(size_t)s + 3],
                                 (double)i / steps, p );
                    out[k++] = dmax( 0.0, p.x );
                    out[k++] = p.y;
                }
            }
            out[k++] = cp[n-1].x;
            out[k++] = cp[n-1].y;
            sectionCache[key] = out;
            return out;
        }

        const std::vector<double>& setback( int density = 1 )
        {
            auto it = setbackCache.find( density );
            if ( it != setbackCache.end() ) return it->second;
            const std::vector<double> sec = sectionPoints( 1.0, density );
            const size_t n = sec.size() / 2;
            std::vector<double> H( n );
            for ( size_t j = 0; j < n; ++j ) H[j] = zBow - stemZ( sec[2 * j + 1] );
            H[n - 1] = 0;
            setbackCache[density] = H;
            return setbackCache[density];
        }
        int sectionCount( int density = 1 ) const
        {
            int c = 0; for ( int s = 0; s < 6; ++s ) c += SPANS[s];
            return c * density + 1;
        }
        std::vector<V3> station( double t, int density = 1 )
        {
            const std::vector<double> sec = sectionPoints( t, density );
            const std::vector<double> H = setback( density );
            const double zs = sheerZ( t ), D = bowBlend( t );
            std::vector<V3> pts;
            pts.reserve( H.size() );
            for ( size_t j = 0; j < H.size(); ++j )
                pts.push_back( V3( sec[2 * j], sec[2 * j + 1], zs - D * H[j] ) );
            return pts;
        }
        std::vector<double> stationParams( int count )
        {
            auto density = []( double t ) { return 1.0 + 2.2 * sstep( 0.62, 1.0, t ) + 0.5 * ( 1.0 - sstep( 0.0, 0.08, t ) ); };
            const int N = 2000;
            std::vector<double> cum( N + 1, 0.0 );
            for ( int i = 1; i <= N; ++i ) cum[(size_t)i] = cum[(size_t)i - 1] + density( ( i - 0.5 ) / N ) / N;
            const double total = cum[(size_t)N];
            std::vector<double> ts;
            ts.reserve( (size_t)count );
            int k = 0;
            for ( int i = 0; i < count; ++i )
            {
                const double target = total * i / ( count - 1 );
                while ( k < N && cum[(size_t)k + 1] < target ) k ++;
                const double f = ( target - cum[(size_t)k] ) / dmax( 1e-12, cum[(size_t)k + 1] - cum[(size_t)k] );
                ts.push_back( i == count - 1 ? 1.0 : ( k + clampD( f, 0.0, 1.0 ) ) / N );
            }
            return ts;
        }

        double halfBreadth( double t, double y )
        {
            const std::vector<double> sec = sectionPoints( t, 2 );
            const size_t n = sec.size() / 2;
            if ( y >= sec[2 * n - 1] ) return sec[2 * n - 2];
            for ( int j = (int)n - 2; j >= 0; --j )
            {
                const double y0 = sec[(size_t)j * 2 + 1], y1 = sec[(size_t)j * 2 + 3];
                if ( y >= y0 && y <= y1 )
                {
                    const double f = ( y - y0 ) / dmax( 1e-9, y1 - y0 );
                    return lerp( sec[(size_t)j * 2], sec[(size_t)j * 2 + 2], f );
                }
            }
            return 0.0;
        }
        double zOnStation( double t, double y )
        {
            const double D = bowBlend( t );
            if ( D == 0 ) return sheerZ( t );
            const std::vector<double> sec = sectionPoints( t, 2 );
            const std::vector<double> H = setback( 2 );
            const size_t n = sec.size() / 2;
            double h = 0;
            if ( y <= sec[1] ) h = H[0];
            else if ( y >= sec[2 * n - 1] ) h = 0;
            else
            {
                for ( size_t j = 0; j < n - 1; ++j )
                {
                    const double y0 = sec[2 * j + 1], y1 = sec[2 * j + 3];
                    if ( y >= y0 && y <= y1 )
                    {
                        h = lerp( H[j], H[j + 1], ( y - y0 ) / dmax( 1e-9, y1 - y0 ) );
                        break;
                    }
                }
            }
            return sheerZ( t ) - D * h;
        }
        double tAt( double z, double y )
        {
            double lo = 0, hi = 1;
            for ( int i = 0; i < 40; ++i )
            {
                const double mid = ( lo + hi ) * 0.5;
                if ( zOnStation( mid, y ) < z ) lo = mid; else hi = mid;
            }
            return ( lo + hi ) * 0.5;
        }
        double hullXAt( double z, double y ) { return halfBreadth( tAt( z, y ), y ); }

        void analyze()
        {
            const int density = 3;
            const int NT = 480;
            const std::vector<double> H = setback( density );
            const size_t nj = H.size();
            std::vector<std::pair<double,double>> wl;
            for ( int i = 0; i <= NT; ++i )
            {
                const double t = (double)i / NT;
                const std::vector<double> sec = sectionPoints( t, density );
                const double zs = sheerZ( t ), D = bowBlend( t );
                for ( size_t j = 0; j < nj - 1; ++j )
                {
                    const double y0 = sec[2 * j + 1], y1 = sec[2 * j + 3];
                    if ( y0 <= 0 && y1 > 0 )
                    {
                        const double f = - y0 / ( y1 - y0 );
                        wl.push_back( std::make_pair( zs - D * lerp( H[j], H[j + 1], f ), lerp( sec[2 * j], sec[2 * j + 2], f ) ) );
                        break;
                    }
                }
            }
            std::sort( wl.begin(), wl.end(), []( const std::pair<double,double>& a, const std::pair<double,double>& b ) { return a.first < b.first; } );
            wlStart = wl.front().first;
            wlEnd = wl.back().first;
            const int TN = 512;
            beamTable.assign( (size_t)TN + 1, 0.0 );
            tableZ0 = wlStart;
            tableDz = ( wlEnd - wlStart ) / TN;
            int k = 0;
            for ( int i = 0; i <= TN; ++i )
            {
                const double zz = wlStart + i * tableDz;
                while ( k < (int)wl.size() - 2 && wl[(size_t)k + 1].first < zz ) k ++;
                const std::pair<double,double>& a = wl[(size_t)k];
                const std::pair<double,double>& b = wl[(size_t)k + 1];
                const double f = clampD( ( zz - a.first ) / dmax( 1e-9, b.first - a.first ), 0.0, 1.0 );
                beamTable[(size_t)i] = lerp( a.second, b.second, f );
            }

            // Rasterize the immersed canoe body (port half) into a bottom height field.
            const double cell = 0.02;
            const double x0 = 0, z0 = zAft - 0.02;
            const int nx = (int)std::ceil( 1.5 / cell );
            const int nz = (int)std::ceil( ( wlEnd + 0.05 - z0 ) / cell );
            fieldBottom.assign( (size_t)nx * nz, std::numeric_limits<float>::infinity() );
            fieldNx = nx; fieldNz = nz; fieldCell = cell; fieldX0 = x0; fieldZ0 = z0;
            std::vector<std::vector<double>> grid;
            grid.reserve( (size_t)NT + 1 );
            for ( int i = 0; i <= NT; ++i )
            {
                const double t = (double)i / NT;
                const std::vector<double> sec = sectionPoints( t, density );
                const double zs = sheerZ( t ), D = bowBlend( t );
                std::vector<double> row( nj * 3 );
                for ( size_t j = 0; j < nj; ++j )
                {
                    row[3 * j] = sec[2 * j];
                    row[3 * j + 1] = sec[2 * j + 1];
                    row[3 * j + 2] = zs - D * H[j];
                }
                grid.push_back( row );
            }
            auto tri = [&]( const double* a, const double* b, const double* c )
            {
                if ( dmin( a[1], dmin( b[1], c[1] ) ) > 0.01 ) return;
                const double minX = dmin( a[0], dmin( b[0], c[0] ) ), maxX = dmax( a[0], dmax( b[0], c[0] ) );
                const double minZ = dmin( a[2], dmin( b[2], c[2] ) ), maxZ = dmax( a[2], dmax( b[2], c[2] ) );
                const int i0 = (int)dmax( 0.0, std::ceil( ( minX - x0 ) / cell - 0.5 ) );
                const int i1 = (int)dmin( (double)nx - 1, std::floor( ( maxX - x0 ) / cell - 0.5 ) );
                const int k0 = (int)dmax( 0.0, std::ceil( ( minZ - z0 ) / cell - 0.5 ) );
                const int k1 = (int)dmin( (double)nz - 1, std::floor( ( maxZ - z0 ) / cell - 0.5 ) );
                if ( i0 > i1 || k0 > k1 ) return;
                const double det = ( b[2] - c[2] ) * ( a[0] - c[0] ) + ( c[0] - b[0] ) * ( a[2] - c[2] );
                if ( std::fabs( det ) < 1e-12 ) return;
                for ( int kk = k0; kk <= k1; ++kk )
                {
                    const double pz = z0 + ( kk + 0.5 ) * cell;
                    for ( int ii = i0; ii <= i1; ++ii )
                    {
                        const double px = x0 + ( ii + 0.5 ) * cell;
                        const double l1 = ( ( b[2] - c[2] ) * ( px - c[0] ) + ( c[0] - b[0] ) * ( pz - c[2] ) ) / det;
                        const double l2 = ( ( c[2] - a[2] ) * ( px - c[0] ) + ( a[0] - c[0] ) * ( pz - c[2] ) ) / det;
                        const double l3 = 1.0 - l1 - l2;
                        if ( l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9 ) continue;
                        const double y = l1 * a[1] + l2 * b[1] + l3 * c[1];
                        const size_t idx = (size_t)kk * nx + ii;
                        if ( y < fieldBottom[idx] ) fieldBottom[idx] = (float)y;
                    }
                }
            };
            for ( int i = 0; i < NT; ++i )
                for ( size_t j = 0; j < nj - 1; ++j )
                {
                    const double* A = &grid[(size_t)i][3 * j];
                    const double* B = &grid[(size_t)i + 1][3 * j];
                    const double* C = &grid[(size_t)i + 1][3 * ( j + 1 )];
                    const double* Dp = &grid[(size_t)i][3 * ( j + 1 )];
                    tri( A, B, C ); tri( A, C, Dp );
                }

            double area = 0, volume = 0, mz = 0, vz = 0, vy = 0;
            for ( int kk = 0; kk < nz; ++kk )
            {
                const double pz = z0 + ( kk + 0.5 ) * cell;
                for ( int ii = 0; ii < nx; ++ii )
                {
                    const double y = fieldBottom[(size_t)kk * nx + ii];
                    if ( ! ( y < 0 ) ) continue;
                    const double dA = cell * cell * 2;
                    area += dA;
                    mz += dA * pz;
                    volume += dA * - y;
                    vz += dA * - y * pz;
                    vy += dA * - y * ( y * 0.5 );
                }
            }
            waterplaneArea = area;
            canoeVolume = volume;
            centerOfFlotationZ = mz / area;
            centerOfBuoyancy = V3( 0, vy / volume, vz / volume );
        }

        double halfBeamAt( double z ) const
        {
            if ( z < wlStart || z > wlEnd ) return 0;
            const double f = ( z - tableZ0 ) / tableDz;
            const int i = (int)dmin( (double)beamTable.size() - 2, dmax( 0.0, std::floor( f ) ) );
            return lerp( beamTable[(size_t)i], beamTable[(size_t)i + 1], clampD( f - i, 0.0, 1.0 ) );
        }
        double draftAt( double z ) const
        {
            const double f = ( z - fieldZ0 ) / fieldCell - 0.5;
            if ( f < -0.5 || f > fieldNz - 0.5 ) return 0;
            const int k = (int)dmin( (double)fieldNz - 2, dmax( 0.0, std::floor( f ) ) );
            const double a = fieldBottom[(size_t)k * fieldNx], b = fieldBottom[(size_t)( k + 1 ) * fieldNx];
            const double da = a < 0 ? -a : 0, db = b < 0 ? -b : 0;
            return lerp( da, db, clampD( f - k, 0.0, 1.0 ) );
        }
        double bottomAt( double x, double z ) const
        {
            const int i = (int)std::floor( ( std::fabs( x ) - fieldX0 ) / fieldCell );
            const int k = (int)std::floor( ( z - fieldZ0 ) / fieldCell );
            if ( i < 0 || i >= fieldNx || k < 0 || k >= fieldNz ) return std::numeric_limits<double>::infinity();
            return fieldBottom[(size_t)k * fieldNx + i];
        }
        std::vector<HullSample> buildHullSamples( int slices = 8 ) const
        {
            const double L = wlEnd - wlStart;
            struct Acc { double a = 0, x2 = 0, z = 0, v = 0; };
            std::vector<std::array<Acc,2>> acc( (size_t)slices );
            for ( int kk = 0; kk < fieldNz; ++kk )
            {
                const double pz = fieldZ0 + ( kk + 0.5 ) * fieldCell;
                const int s = (int)dmin( (double)slices - 1, dmax( 0.0, std::floor( ( pz - wlStart ) / L * slices ) ) );
                const double hb = halfBeamAt( pz );
                for ( int ii = 0; ii < fieldNx; ++ii )
                {
                    const double y = fieldBottom[(size_t)kk * fieldNx + ii];
                    if ( ! ( y < 0 ) ) continue;
                    const double px = fieldX0 + ( ii + 0.5 ) * fieldCell;
                    const int strip = ( hb > 0 && px > hb * 0.5 ) ? 1 : 0;
                    const double dA = fieldCell * fieldCell;
                    Acc& c = acc[(size_t)s][(size_t)strip];
                    c.a += dA; c.x2 += dA * px * px; c.z += dA * pz; c.v += dA * - y;
                }
            }
            std::vector<HullSample> samples;
            for ( int s = 0; s < slices; ++s )
                for ( int strip = 0; strip < 2; ++strip )
                {
                    const Acc& c = acc[(size_t)s][(size_t)strip];
                    if ( c.a <= 0 ) continue;
                    const double x = std::sqrt( c.x2 / c.a ), z = c.z / c.a, y = - c.v / c.a;
                    const double bottomY = dmin( 0.0, bottomAt( x, z ) );
                    samples.push_back( HullSample{ V3( x, y, z ), c.a, - y, bottomY } );
                    samples.push_back( HullSample{ V3( - x, y, z ), c.a, - y, bottomY } );
                }
            return samples;
        }
    };


    // ---------------------------------------------------------------- HullBuilder
    struct Palette
    {
        uint32_t gelcoat = 0xf1eee6;
        uint32_t lining = 0xe9e6dc;
        uint32_t deck = 0xe2ddcf;
        uint32_t antifouling = 0x7a1d15;
        uint32_t stainless = 0xd0d3d6;
    };
    inline const Palette& palette() { static Palette p; return p; }
    inline std::array<double,2> uvZY( const V3& p, int, int, double, double ) { return { p.z, p.y }; }
    inline std::array<double,2> uvXZ( const V3& p, int, int, double, double ) { return { p.x, p.z }; }

    // Vertices not referenced by any triangle get a sane normal.
    inline void fixUnusedNormals( Geometry& g, const V3& n )
    {
        for ( int i = 0; i < g.vcount(); ++i )
        {
            const V3 v = g.getNrm( i );
            if ( std::hypot( v.x, std::hypot( v.y, v.z ) ) < 0.5 ) g.setNrm( i, n );
        }
    }
    // Flip a geometry so normals point along outward(p) on average.
    inline void orientOutward( Geometry& g, const std::function<V3( const V3& )>& outwardFn, const V3& fallback )
    {
        double dot = 0;
        for ( int i = 0; i < g.vcount(); ++i )
        {
            const V3 a = g.getPos( i ), b = g.getNrm( i );
            const V3 o = outwardFn( a );
            dot += o.lengthSq() > 1e-10 ? b.dot( o ) : b.dot( fallback );
        }
        if ( dot < 0 )
        {
            std::vector<uint32_t> idx = g.index;
            for ( size_t i = 0; i < idx.size(); i += 3 ) std::swap( idx[i + 1], idx[i + 2] );
            g.setIndex( idx );
            g.computeVertexNormals();
        }
    }

    inline void buildShell( GeoKit& kit, HullLines& L )
    {
        const std::vector<double> ts = L.stationParams( 60 );
        std::vector<std::vector<V3>> rows;
        for ( double t : ts ) rows.push_back( L.station( t, 1 ) );
        const UvFn uvFn = UvFn( uvZY );
        kit.add( "hull", gridSurface( rows, uvFn ) );
        std::vector<std::vector<V3>> mirrored;
        for ( const auto& r : rows )
        {
            std::vector<V3> mr;
            for ( const V3& p : r ) mr.push_back( V3( -p.x, p.y, p.z ) );
            mirrored.push_back( mr );
        }
        kit.add( "hull", gridSurface( mirrored, true, uvFn ) );

        // transom: strips between the port and starboard halves of the t = 0 section
        const std::vector<V3>& sec = rows[0];
        Geometry g;
        for ( const V3& p : sec )
        {
            g.addPos( p.x, p.y, p.z );
            g.addPos( -p.x, p.y, p.z );
            g.addUV( p.x, p.y );
            g.addUV( -p.x, p.y );
        }
        for ( int j = 0; j < (int)sec.size() - 1; ++j )
        {
            const uint32_t a = (uint32_t)( 2 * j ), b = (uint32_t)( 2 * j + 1 );
            const uint32_t c = (uint32_t)( 2 * j + 2 ), d = (uint32_t)( 2 * j + 3 );
            if ( sec[(size_t)j].x > 1e-5 ) { g.index.push_back( a ); g.index.push_back( b ); g.index.push_back( c ); }
            g.index.push_back( b ); g.index.push_back( d ); g.index.push_back( c );
        }
        orientTowards( g, V3( 0, 0, -1 ) );
        g.computeVertexNormals();
        fixUnusedNormals( g, V3( 0, 0, -1 ) );
        kit.add( "hull", g );
    }

    // Keel bottom profile (z, y): shallow at the forefoot, deepest at the prop aperture.
    inline const std::vector<V2>& keelProfile()
    {
        static const std::vector<V2> P = {
            V2( 3.74, -0.093 ), V2( 3.3, -0.2 ), V2( 3.0, -0.265 ), V2( 1.5, -0.5 ),
            V2( 0, -0.62 ), V2( -1.5, -0.7 ), V2( -3.05, -0.77 )
        };
        return P;
    }
    inline double keelBottomAt( double z )
    {
        const std::vector<V2>& P = keelProfile();
        if ( z >= P[0].x ) return P[0].y;
        if ( z <= P[P.size()-1].x ) return P[P.size()-1].y;
        int i = 0;
        while ( i < (int)P.size() - 2 && z < P[(size_t)i + 1].x ) i ++;
        const V2& p0 = P[(size_t)dmax( 0, i - 1 )];
        const V2& p1 = P[(size_t)i];
        const V2& p2 = P[(size_t)i + 1];
        const V2& p3 = P[(size_t)dmin( (double)P.size() - 1, (double)i + 2 )];
        const double f = ( p1.x - z ) / ( p1.x - p2.x );
        const double f2 = f * f, f3 = f2 * f;
        return 0.5 * ( 2 * p1.y + ( -p0.y + p2.y ) * f
                     + ( 2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y ) * f2
                     + ( -p0.y + 3 * p1.y - 3 * p2.y + p3.y ) * f3 );
    }
    struct Keel { double zFront = 3.74, zAft = -3.05, shoeAft = -3.68, bottom = -0.77, shoeTop = -0.74; };
    inline const Keel& keel() { static Keel k; return k; }

    inline void buildKeel( GeoKit& kit, HullLines& L )
    {
        const Keel& K = keel();
        const int N = 32;
        std::vector<std::vector<V3>> profiles;
        for ( int i = 0; i <= N; ++i )
        {
            const double f = (double)i / N;
            const double z = lerp( K.zAft, K.zFront, std::pow( f, 0.9 ) );
            const double yB = keelBottomAt( z );
            const double canoe = - L.draftAt( z );
            const double yTop = dmax( canoe + 0.06, yB + 0.02 );
            const double fwd = sstep( 2.6, K.zFront, z );
            const double wt = lerp( 0.065, 0.012, fwd );
            const double wb = lerp( 0.042, 0.008, fwd );
            const double mid = lerp( yTop, yB, 0.55 );
            const double half[5][2] = {
                { wt, yTop }, { lerp( wt, wb, 0.6 ), mid }, { wb, yB + 0.035 }, { wb * 0.75, yB + 0.012 }, { wb * 0.35, yB + 0.002 }
            };
            std::vector<V3> prof;
            for ( const auto& h : half ) prof.push_back( V3( h[0], h[1], z ) );
            prof.push_back( V3( 0, yB, z ) );
            for ( int k = 4; k >= 0; --k ) prof.push_back( V3( -half[k][0], half[k][1], z ) );
            profiles.push_back( prof );
        }
        Geometry g = loft( profiles );
        orientOutward( g, []( const V3& p ) { return V3( p.x, 0, 0 ); }, V3( 0, -1, 0 ) );
        kit.add( "hull", g );
        kit.add( "hull", fanCap( profiles[0], V3( 0, 0, -1 ) ) );
        kit.add( "hull", fanCap( profiles[(size_t)N], V3( 0, 0, 1 ) ) );

        const double shoeLen = K.zAft - K.shoeAft;
        Geometry shoe = box( 0.075, K.shoeTop - K.bottom, shoeLen );
        shoe.translate( 0, ( K.shoeTop + K.bottom ) / 2, ( K.zAft + K.shoeAft ) / 2 );
        kit.add( "hull", shoe );

        kit.add( "fittings", rod( V3( 0, K.shoeTop, -3.58 ), V3( 0, K.shoeTop + 0.03, -3.58 ), 0.03, 10 ), OC( 0xb0764a, 0.4, 1 ) );
        kit.add( "fittings", rod( V3( 0, -0.53, K.zAft + 0.02 ), V3( 0, -0.53, -3.27 ), 0.024, 10 ), OC( 0xc9ccd0, 0.25, 1 ) );
        kit.add( "hull", rod( V3( 0, -0.53, K.zAft + 0.06 ), V3( 0, -0.53, K.zAft - 0.03 ), 0.05, 12, 0.04 ) );
    }

    inline double keelVolume( HullLines& L )
    {
        const Keel& K = keel();
        const int N = 240;
        const double dz = ( K.zFront - K.zAft ) / N;
        double v = 0;
        for ( int i = 0; i < N; ++i )
        {
            const double z = K.zAft + ( i + 0.5 ) * dz;
            const double h = dmax( 0.0, - L.draftAt( z ) - keelBottomAt( z ) );
            const double fwd = sstep( 2.6, K.zFront, z );
            v += ( lerp( 0.065, 0.012, fwd ) + lerp( 0.042, 0.008, fwd ) ) * h * dz;
        }
        return v + 0.075 * ( K.shoeTop - K.bottom ) * ( K.zAft - K.shoeAft );
    }

    inline double innerX( HullLines& L, double t, double y ) { return L.halfBreadth( t, y ) - L.shell; }

    inline void buildLining( GeoKit& kit, HullLines& L )
    {
        const double tA = L.shell / L.length;
        const double tF = L.tAtSheerZ( L.houseFront );
        const int NS = 40, NY = 7;
        std::vector<std::vector<V3>> rows;
        for ( int i = 0; i <= NS; ++i )
        {
            const double t = lerp( tA, tF, (double)i / NS );
            const double z = L.sheerZ( t );
            const double yTop = L.sheerY( t );
            std::vector<V3> row;
            for ( int k = 0; k <= NY; ++k )
            {
                const double y = lerp( L.deckY, yTop, (double)k / NY );
                row.push_back( V3( innerX( L, t, y ), y, z ) );
            }
            rows.push_back( row );
        }
        const UvFn uvFn = UvFn( uvZY );
        Geometry port = gridSurface( rows, true, uvFn );
        std::vector<std::vector<V3>> mirrored;
        for ( const auto& r : rows )
        {
            std::vector<V3> mr;
            for ( const V3& p : r ) mr.push_back( V3( -p.x, p.y, p.z ) );
            mirrored.push_back( mr );
        }
        Geometry star = gridSurface( mirrored, uvFn );
        kit.add( "gelcoat", port, OC( palette().lining, 0.4 ) );
        kit.add( "gelcoat", star, OC( palette().lining, 0.4 ) );

        const double zT = L.zAft + L.shell;
        Geometry g;
        for ( int k = 0; k <= NY; ++k )
        {
            const double y = lerp( L.deckY, L.sheerY( tA ), (double)k / NY );
            const double x = innerX( L, tA, y );
            g.addPos( x, y, zT ); g.addPos( -x, y, zT );
            g.addUV( x, y ); g.addUV( -x, y );
        }
        for ( int k = 0; k < NY; ++k )
        {
            const uint32_t a = (uint32_t)( 2 * k ), b = (uint32_t)( 2 * k + 1 );
            const uint32_t c = (uint32_t)( 2 * k + 2 ), d = (uint32_t)( 2 * k + 3 );
            g.index.push_back( a ); g.index.push_back( c ); g.index.push_back( b );
            g.index.push_back( b ); g.index.push_back( c ); g.index.push_back( d );
        }
        orientTowards( g, V3( 0, 0, 1 ) );
        g.computeVertexNormals();
        kit.add( "gelcoat", g, OC( palette().lining, 0.4 ) );
    }

    inline double foredeckY( HullLines& L, double t, double x )
    {
        const double xe = dmax( 1e-3, L.sheerX( t ) - L.shell );
        const double f = dmin( 1.0, std::fabs( x ) / xe );
        return L.sheerY( t ) + 0.06 * ( 1.0 - f * f );
    }

    inline double houseHalfWidth( HullLines& L, double z );

    inline void buildDecks( GeoKit& kit, HullLines& L )
    {
        const double tA = L.shell / L.length;
        const double tF = L.tAtSheerZ( L.houseFront );
        const Opts grip = OC( palette().deck, 0.5, 0, 1 );
        const UvFn uvFn = UvFn( uvXZ );

        const int NS = 40, NX = 8;
        std::vector<std::vector<V3>> sole;
        for ( int i = 0; i <= NS; ++i )
        {
            const double t = lerp( tA, tF, (double)i / NS );
            const double z = L.sheerZ( t );
            const double xe = innerX( L, t, L.deckY );
            std::vector<V3> row;
            for ( int k = 0; k <= NX; ++k ) row.push_back( V3( lerp( xe, -xe, (double)k / NX ), L.deckY, z ) );
            sole.push_back( row );
        }
        Geometry gs = gridSurface( sole, uvFn );
        orientTowards( gs, V3( 0, 1, 0 ) );
        gs.computeVertexNormals();
        kit.add( "gelcoat", gs, grip );

        const int NF = 30, NFX = 12;
        double tDeckEnd = 1;
        while ( L.sheerX( tDeckEnd ) - L.shell < 0.012 ) tDeckEnd -= 0.0005;
        std::vector<std::vector<V3>> fore;
        for ( int i = 0; i <= NF; ++i )
        {
            const double t = lerp( tF, tDeckEnd, 1.0 - std::pow( 1.0 - (double)i / NF, 1.3 ) );
            const double z = L.sheerZ( t );
            const double xe = dmax( 0.012, L.sheerX( t ) - L.shell );
            std::vector<V3> row;
            for ( int k = 0; k <= NFX; ++k )
            {
                const double x = lerp( xe, -xe, (double)k / NFX );
                row.push_back( V3( x, foredeckY( L, t, x ), z ) );
            }
            fore.push_back( row );
        }
        Geometry gf = gridSurface( fore, uvFn );
        orientTowards( gf, V3( 0, 1, 0 ) );
        gf.computeVertexNormals();
        kit.add( "gelcoat", gf, grip );

        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            std::vector<V2> outline;
            const int NZ = 12;
            const double z0 = L.houseBack, z1 = L.houseFront;
            for ( int i = 0; i <= NZ; ++i )
            {
                const double z = lerp( z0, z1, (double)i / NZ );
                outline.push_back( V2( z, houseHalfWidth( L, z ) - 0.045 ) );
            }
            for ( int i = NZ; i >= 0; --i )
            {
                const double z = lerp( z0, z1, (double)i / NZ );
                outline.push_back( V2( z, L.sheerX( L.tAtSheerZ( z ) ) - L.shell + 0.01 ) );
            }
            Geometry g = slab( outline, [&]( double u, double v, int side ) {
                const double t = L.tAtSheerZ( u );
                return V3( s * v, L.sheerY( t ) - ( side ? 0.04 : 0.0 ), u );
            } );
            auxVertices( g, [&]( const V3& p, int ) {
                return std::array<double,4>{ 0.5, 0, p.y > L.sheerY( L.tAtSheerZ( p.z ) ) - 0.02 ? 1.0 : 0.0, 0 };
            } );
            kit.add( "gelcoat", g, OC( palette().deck ) );
        }

        const double hy = L.deckY + 0.008;
        const double hatch[4][4] = { { 0.74, 0.03, 0, -1.25 }, { 0.74, 0.03, 0, -1.95 }, { 0.03, 0.73, 0.355, -1.6 }, { 0.03, 0.73, -0.355, -1.6 } };
        for ( const auto& h : hatch )
        {
            Geometry b = box( h[0], 0.016, h[1] );
            b.translate( h[2], hy, h[3] );
            kit.add( "gelcoat", b, OC( 0xd6d1c4, 0.45 ) );
        }
        kit.add( "fittings", rod( V3( -0.05, L.deckY + 0.004, -1.45 ), V3( 0.05, L.deckY + 0.004, -1.45 ), 0.006, 6 ), OC( palette().stainless, 0.3, 1 ) );
    }

    inline double houseHalfWidth( HullLines& L, double z ) { return L.sheerX( L.tAtSheerZ( z ) ) - 0.2; }

    const double CAP_H = 0.045;
    inline std::vector<V3> capProfile( double xi, double xo, double y0, double z, double sign )
    {
        const double xm = ( xi + xo ) / 2;
        const double pts[8][2] = {
            { xi, y0 - 0.012 }, { xi, y0 + CAP_H - 0.012 }, { xi + 0.01, y0 + CAP_H - 0.002 }, { xm, y0 + CAP_H + 0.004 },
            { xo - 0.01, y0 + CAP_H - 0.002 }, { xo, y0 + CAP_H - 0.012 }, { xo, y0 - 0.026 }, { xo - 0.018, y0 - 0.03 }
        };
        std::vector<V3> out;
        for ( const auto& p : pts ) out.push_back( V3( sign * dmax( 0.0, p[0] ), p[1], z ) );
        return out;
    }
    inline void woodUV( Geometry& g, const std::vector<std::vector<V3>>& profiles )
    {
        const size_t nj = profiles[0].size();
        double u = 0;
        for ( size_t i = 0; i < profiles.size(); ++i )
        {
            if ( i > 0 ) u += profiles[i][3].distanceTo( profiles[i - 1][3] );
            double v = 0;
            for ( size_t j = 0; j < nj; ++j )
            {
                if ( j > 0 ) v += profiles[i][j].distanceTo( profiles[i][j - 1] );
                g.uv[( i * nj + j ) * 2] = (float)u;
                g.uv[( i * nj + j ) * 2 + 1] = (float)v;
            }
        }
    }

    inline void buildGunwale( GeoKit& kit, HullLines& L )
    {
        const double tStart = ( L.shell + 0.03 ) / L.length;
        const int N = 60;
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            std::vector<std::vector<V3>> profiles;
            for ( int i = 0; i <= N; ++i )
            {
                const double t = lerp( tStart, 1.0, 1.0 - std::pow( 1.0 - (double)i / N, 1.25 ) );
                const double xs = L.sheerX( t );
                double z = L.sheerZ( t );
                double xo = xs + 0.022;
                if ( i == N ) { xo = 0; z += 0.03; }
                profiles.push_back( capProfile( dmax( 0.0, xs - L.shell - 0.03 ), xo, L.sheerY( t ), z, s ) );
            }
            Geometry g = loft( profiles );
            orientOutward( g, [&]( const V3& p ) {
                return V3( p.x - s * ( L.sheerX( L.tAtSheerZ( p.z ) ) - 0.03 ),
                           p.y - L.sheerY( L.tAtSheerZ( p.z ) ) - 0.01, 0 );
            }, V3( 0, 1, 0 ) );
            woodUV( g, profiles );
            kit.add( "wood", g, OR( 0.32 ) );
            kit.add( "wood", fanCap( profiles[0], V3( 0, 0, -1 ) ), OR( 0.32 ) );
        }
        const double y0 = L.sheerY( 0 );
        const double xo = L.sheerX( 0 ) + 0.022;
        const double zi = L.zAft + L.shell + 0.03, zo = L.zAft - 0.022;
        auto prof = [&]( double x ) {
            std::vector<V3> pts;
            for ( const V3& p : capProfile( 0, zi - zo, 0, 0, 1 ) ) pts.push_back( V3( x, y0 + p.y, zi - p.x ) );
            return pts;
        };
        std::vector<std::vector<V3>> tprofiles;
        for ( int i = 0; i <= 8; ++i ) tprofiles.push_back( prof( lerp( -xo, xo, (double)i / 8 ) ) );
        Geometry tg = loft( tprofiles );
        orientOutward( tg, [&]( const V3& p ) { return V3( 0, p.y - y0 - 0.01, p.z - ( zi + zo ) / 2 ); }, V3( 0, 1, 0 ) );
        woodUV( tg, tprofiles );
        kit.add( "wood", tg, OR( 0.32 ) );
        kit.add( "wood", fanCap( tprofiles[0], V3( -1, 0, 0 ) ), OR( 0.32 ) );
        kit.add( "wood", fanCap( tprofiles[8], V3( 1, 0, 0 ) ), OR( 0.32 ) );
    }

    inline void buildRubrail( GeoKit& kit, HullLines& L )
    {
        const int N = 50;
        double ANG[7];
        const double angDeg[7] = { -90, -60, -30, 0, 30, 60, 90 };
        for ( int i = 0; i < 7; ++i ) ANG[i] = angDeg[i] * PI / 180.0;
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            std::vector<V3> centers;
            for ( int i = 0; i <= N; ++i )
            {
                const double t = lerp( 0.0, 0.992, 1.0 - std::pow( 1.0 - (double)i / N, 1.25 ) );
                const double y = L.sheerY( t ) - 0.07;
                const double x = L.halfBreadth( t, y );
                centers.push_back( V3( x, y, L.zOnStation( t, y ) ) );
            }
            std::vector<std::vector<V3>> profiles;
            std::vector<V3> strip;
            for ( int i = 0; i <= N; ++i )
            {
                const V3& c = centers[(size_t)i];
                const V3& a = centers[(size_t)dmax( 0, i - 1 )];
                const V3& b = centers[(size_t)dmin( N, i + 1 )];
                const double dz = b.z - a.z, dx = b.x - a.x;
                const double len = std::hypot( dx, dz ) != 0 ? std::hypot( dx, dz ) : 1.0;
                const double nx = dz / len, nz = -dx / len;
                std::vector<V3> prof;
                for ( int ai = 0; ai < 7; ++ai )
                {
                    const double ang = ANG[ai];
                    const double o = 0.036 * std::cos( ang ) - 0.006;
                    prof.push_back( V3( s * ( c.x + nx * o ), c.y + 0.03 * std::sin( ang ), c.z + nz * o ) );
                }
                profiles.push_back( prof );
                strip.push_back( V3( s * ( c.x + nx * 0.034 ), c.y, c.z + nz * 0.034 ) );
            }
            Geometry g = loft( profiles );
            orientOutward( g, [s]( const V3& ) { return V3( s, 0, 0 ); }, V3( s, 0, 0 ) );
            woodUV( g, profiles );
            kit.add( "wood", g, OR( 0.35 ) );
            kit.add( "wood", fanCap( profiles[0], V3( 0, 0, -1 ) ), OR( 0.35 ) );
            kit.add( "wood", fanCap( profiles[(size_t)N], V3( 0, 0, 1 ) ), OR( 0.35 ) );
            kit.add( "fittings", tube( strip, 0.0065, 64, 4 ), OC( palette().stainless, 0.22, 1 ) );
        }
        const double y = L.sheerY( 0 ) - 0.07;
        const double xo = L.sheerX( 0 ) + 0.015;
        std::vector<std::vector<V3>> tprof;
        for ( int i = 0; i <= 6; ++i )
        {
            const double x = lerp( -xo, xo, (double)i / 6 );
            std::vector<V3> prof;
            for ( int ai = 0; ai < 7; ++ai )
            {
                const double ang = ANG[ai];
                prof.push_back( V3( x, y + 0.03 * std::sin( ang ), L.zAft - ( 0.036 * std::cos( ang ) - 0.006 ) ) );
            }
            tprof.push_back( prof );
        }
        Geometry tg = loft( tprof );
        orientOutward( tg, [&]( const V3& p ) { return V3( 0, 0, p.z - L.zAft + 0.001 ); }, V3( 0, 0, -1 ) );
        woodUV( tg, tprof );
        kit.add( "wood", tg, OR( 0.35 ) );
        kit.add( "wood", fanCap( tprof[0], V3( -1, 0, 0 ) ), OR( 0.35 ) );
        kit.add( "wood", fanCap( tprof[6], V3( 1, 0, 0 ) ), OR( 0.35 ) );
    }

    inline void buildHull( GeoKit& kit, HullLines& L )
    {
        buildShell( kit, L );
        buildKeel( kit, L );
        buildLining( kit, L );
        buildDecks( kit, L );
        buildGunwale( kit, L );
        buildRubrail( kit, L );
    }


    // ---------------------------------------------------------------- DeckGear
    struct TrapDef { double L = 0.95, W = 0.55, H = 0.37; };
    inline const TrapDef& trapDef() { static TrapDef t; return t; }
    struct TrapRow { double x, level, z, yaw; uint32_t col; };
    inline const std::vector<TrapRow>& traps()
    {
        static const std::vector<TrapRow> T = {
            { 0.66, 0, -3.25, 0.02, 0xd8b21c },
            { 0.66, 1, -3.23, -0.03, 0x2f7a3c },
            { 0.64, 0, -2.2, -0.04, 0xd8b21c },
            { -0.68, 0, -3.25, 0.03, 0x1f2326 }
        };
        return T;
    }
    struct HaulerDef { double x = -1.0, z = -0.62, y = 1.34; };
    inline const HaulerDef& hauler() { static HaulerDef h; return h; }
    inline const std::vector<std::array<double,2>>& fenders()
    {
        static const std::vector<std::array<double,2>> F = { { -1, -2.4 }, { -1, -1.05 }, { -1, 0.65 }, { 1, -1.7 } };
        return F;
    }

    struct GeoOpts { Geometry g; Opts opts; };
    // Maine lobster buoy: lathe bands + spindle; origin at the buoy base.
    inline std::vector<GeoOpts> buoyGeometry( const std::vector<uint32_t>& colorsIn = std::vector<uint32_t>(), double stick = 0.35 )
    {
        std::vector<uint32_t> colors = colorsIn;
        if ( colors.empty() ) { colors = { 0xff6a13, 0xf4f1ea, 0x1d4f9c }; }
        std::vector<std::vector<V2>> bands;
        bands.push_back( { V2( 0, 0 ), V2( 0.03, 0.004 ), V2( 0.055, 0.025 ), V2( 0.07, 0.07 ), V2( 0.075, 0.12 ), V2( 0.075, 0.17 ) } );
        bands.push_back( { V2( 0.075, 0.17 ), V2( 0.075, 0.22 ), V2( 0.075, 0.27 ) } );
        bands.push_back( { V2( 0.075, 0.27 ), V2( 0.074, 0.33 ), V2( 0.068, 0.39 ), V2( 0.052, 0.435 ), V2( 0.03, 0.455 ), V2( 0, 0.46 ) } );
        std::vector<GeoOpts> out;
        for ( size_t i = 0; i < bands.size(); ++i )
        {
            GeoOpts g; g.g = lathe( bands[i], 12 ); g.opts = OC( colors[i], 0.55 ); out.push_back( g );
        }
        Geometry spindle = cylinder( 0.011, 0.013, 0.46 + stick + 0.06, 6 );
        spindle.translate( 0, ( 0.46 + stick - 0.06 ) / 2, 0 );
        GeoOpts sp; sp.g = spindle; sp.opts = OC( 0x9c7a4c, 0.75 ); out.push_back( sp );
        return out;
    }

    // A face quad (metres UV) for the trap bucket; aux carries the face size for the frame border.
    inline GeoOpts trapFace( const V3& a, const V3& b, const V3& c, const V3& d, double w, double h, double pattern = 0 )
    {
        Geometry g;
        g.addPos( a.x, a.y, a.z ); g.addPos( b.x, b.y, b.z ); g.addPos( c.x, c.y, c.z ); g.addPos( d.x, d.y, d.z );
        g.addUV( 0, 0 ); g.addUV( w, 0 ); g.addUV( w, h ); g.addUV( 0, h );
        g.index.push_back( 0 ); g.index.push_back( 1 ); g.index.push_back( 2 );
        g.index.push_back( 0 ); g.index.push_back( 2 ); g.index.push_back( 3 );
        g.computeVertexNormals();
        GeoOpts r; r.g = g; r.opts = OC( 0xffffff, w, h, pattern ); r.opts.hasColor = false;
        r.opts.rough = w; r.opts.metal = h; r.opts.pattern = pattern;
        return r;
    }

    inline void buildTraps( GeoKit& kit, HullLines& L )
    {
        const TrapDef& TRAP = trapDef();
        for ( const TrapRow& row : traps() )
        {
            const double y0 = L.deckY + 0.03 + row.level * ( TRAP.H + 0.035 );
            const Mat4 m = mat4( row.x, y0, row.z, 0, row.yaw, 0 );
            auto add = [&]( GeoOpts f, uint32_t color ) {
                f.g.applyMatrix4( m );
                Opts o = f.opts; o.hasColor = true; o.color = C( color );
                kit.add( "trap", f.g, o );
            };
            const double hw = TRAP.W / 2, hl = TRAP.L / 2;
            add( trapFace( V3( -hw, 0, hl ), V3( hw, 0, hl ), V3( hw, TRAP.H, hl ), V3( -hw, TRAP.H, hl ), TRAP.W, TRAP.H ), row.col );
            add( trapFace( V3( hw, 0, -hl ), V3( -hw, 0, -hl ), V3( -hw, TRAP.H, -hl ), V3( hw, TRAP.H, -hl ), TRAP.W, TRAP.H ), row.col );
            add( trapFace( V3( hw, 0, hl ), V3( hw, 0, -hl ), V3( hw, TRAP.H, -hl ), V3( hw, TRAP.H, hl ), TRAP.L, TRAP.H ), row.col );
            add( trapFace( V3( -hw, 0, -hl ), V3( -hw, 0, hl ), V3( -hw, TRAP.H, hl ), V3( -hw, TRAP.H, -hl ), TRAP.L, TRAP.H ), row.col );
            add( trapFace( V3( -hw, TRAP.H, hl ), V3( hw, TRAP.H, hl ), V3( hw, TRAP.H, -hl ), V3( -hw, TRAP.H, -hl ), TRAP.W, TRAP.L ), row.col );
            add( trapFace( V3( -hw, 0, -hl ), V3( hw, 0, -hl ), V3( hw, 0, hl ), V3( -hw, 0, hl ), TRAP.W, TRAP.L ), row.col );
            add( trapFace( V3( -hw, 0, 0.08 ), V3( hw, 0, 0.08 ), V3( hw, TRAP.H, 0.08 ), V3( -hw, TRAP.H, 0.08 ), TRAP.W, TRAP.H ), row.col );

            const uint32_t net = 0x264f6e;
            for ( int si = 0; si < 2; ++si )
            {
                const double s = si == 0 ? 1.0 : -1.0;
                const double zc = -0.2, yc = TRAP.H * 0.5;
                const V3 o[4] = {
                    V3( s * hw, yc - 0.12, zc - 0.15 ), V3( s * hw, yc - 0.12, zc + 0.15 ),
                    V3( s * hw, yc + 0.12, zc + 0.15 ), V3( s * hw, yc + 0.12, zc - 0.15 )
                };
                const V3 in[4] = {
                    V3( s * 0.07, yc - 0.045, zc - 0.06 ), V3( s * 0.07, yc - 0.045, zc + 0.06 ),
                    V3( s * 0.07, yc + 0.045, zc + 0.06 ), V3( s * 0.07, yc + 0.045, zc - 0.06 )
                };
                for ( int k = 0; k < 4; ++k )
                {
                    const int k1 = ( k + 1 ) % 4;
                    add( trapFace( o[k], o[k1], in[k1], in[k], o[k].distanceTo( o[k1] ), o[k].distanceTo( in[k] ), 1 ), net );
                }
            }
            for ( double rx : { -0.2, 0.0, 0.2 } )
            {
                Geometry r = box( 0.05, 0.032, TRAP.L + 0.02 );
                r.translate( rx, -0.012, 0 );
                r.applyMatrix4( m );
                kit.add( "wood", r, OC( 0x9a9a92, 0.8 ) );
            }
            for ( double bz : { -0.3, 0.3 } )
            {
                Geometry b = box( 0.2, 0.06, 0.09 );
                b.translate( 0.05, 0.035, bz );
                b.applyMatrix4( m );
                kit.add( "fittings", b, OC( 0x8e3a26, 0.9 ) );
            }
            Geometry bag = sphere( 0.06, 8, 6 );
            bag.scale( 1, 1.3, 1 );
            bag.translate( 0, TRAP.H - 0.1, -0.2 );
            bag.applyMatrix4( m );
            kit.add( "fittings", bag, OC( 0xb3261e, 0.8 ) );
        }
    }

    inline void buildHauler( GeoKit& kit, HullLines& L )
    {
        const HaulerDef& HAULER = hauler();
        const Opts STAINLESS = OC( palette().stainless, 0.22, 1 );
        const Opts GALV = OC( 0xa3a7ab, 0.35, 1 );
        const Opts BLACK = OC( 0x1a1b1d, 0.55 );
        const double t = L.tAtSheerZ( -0.78 );
        const double xg = - ( L.sheerX( t ) - 0.035 ), yg = L.sheerY( t ) + 0.045;
        const std::vector<V3> pts = {
            V3( xg, yg, -0.8 ), V3( xg - 0.02, yg + 0.45, -0.78 ), V3( xg - 0.05, 1.86, -0.76 ),
            V3( xg - 0.13, 2.06, -0.74 ), V3( xg - 0.3, 2.11, -0.73 ), V3( xg - 0.43, 2.07, -0.72 )
        };
        kit.add( "fittings", tube( pts, 0.03, 32, 8 ), STAINLESS );
        Geometry foot = roundedBox( 0.12, 0.02, 0.16, 0.008, 1 );
        foot.translate( xg, yg + 0.01, -0.8 );
        kit.add( "fittings", foot, STAINLESS );
        const V3 tip = pts.back();
        Geometry tipCap = sphere( 0.03, 10, 6 );
        tipCap.translate( tip.x, tip.y, tip.z );
        kit.add( "fittings", tipCap, STAINLESS );
        V3 tipDown = tip.clone().add( V3( 0, -0.12, 0 ) );
        kit.add( "fittings", rod( tip, tipDown, 0.01, 6 ), STAINLESS );
        const V3 bc = tip.clone().add( V3( 0, -0.22, 0 ) );
        for ( double dz : { -0.022, 0.022 } )
        {
            Geometry cheek = cylinder( 0.085, 0.085, 0.01, 16 );
            cheek.applyMatrix4( mat4( bc.x, bc.y, bc.z + dz, PI / 2, 0, 0 ) );
            kit.add( "fittings", cheek, GALV );
        }
        Geometry sheave = cylinder( 0.07, 0.07, 0.034, 16 );
        sheave.applyMatrix4( mat4( bc.x, bc.y, bc.z, PI / 2, 0, 0 ) );
        kit.add( "fittings", sheave, OC( 0x2b2d30, 0.6 ) );

        const double x = HAULER.x, y = HAULER.y, z = HAULER.z;
        kit.add( "fittings", rod( V3( x, L.deckY, z + 0.1 ), V3( x, y - 0.1, z + 0.1 ), 0.038, 12 ), GALV );
        Geometry plate = box( 0.2, 0.012, 0.2 );
        plate.translate( x, L.deckY + 0.006, z + 0.1 );
        kit.add( "fittings", plate, GALV );
        Geometry motor = cylinder( 0.075, 0.075, 0.17, 18 );
        motor.applyMatrix4( mat4( x, y, z + 0.13, PI / 2, 0, 0 ) );
        kit.add( "fittings", motor, OC( 0x3a4048, 0.45, 0.3 ) );
        Geometry head = lathe( { V2( 0, -0.05 ), V2( 0.2, -0.05 ), V2( 0.205, -0.04 ), V2( 0.1, -0.006 ), V2( 0.1, 0.006 ),
                                 V2( 0.205, 0.04 ), V2( 0.2, 0.05 ), V2( 0, 0.05 ) }, 28 );
        head.applyMatrix4( mat4( x, y, z, PI / 2, 0, 0 ) );
        kit.add( "fittings", head, GALV );
        Geometry hubCap = cylinder( 0.04, 0.05, 0.03, 12 );
        hubCap.applyMatrix4( mat4( x, y, z - 0.06, PI / 2, 0, 0 ) );
        kit.add( "fittings", hubCap, GALV );
        kit.add( "fittings", tube( { V3( x + 0.05, y, z + 0.2 ), V3( x + 0.12, y - 0.2, z + 0.3 ), V3( x + 0.1, 0.6, z + 0.28 ), V3( x + 0.06, L.deckY + 0.02, z + 0.25 ) }, 0.012, 20, 5 ), BLACK );
        kit.add( "fittings", tube( { V3( x - 0.05, y, z + 0.2 ), V3( x - 0.02, y - 0.25, z + 0.32 ), V3( x + 0.02, 0.62, z + 0.3 ), V3( x + 0.02, L.deckY + 0.02, z + 0.28 ) }, 0.012, 20, 5 ), BLACK );
        const std::vector<V3> rope = {
            bc.clone().add( V3( 0.07, 0, 0 ) ), V3( x - 0.3, y + 0.35, z + 0.02 ), V3( x - 0.12, y + 0.2, z ),
            V3( x + 0.2, y - 0.02, z - 0.01 ), V3( x + 0.16, y - 0.25, z - 0.01 ), V3( x + 0.05, 0.72, z - 0.1 ),
            V3( x + 0.2, L.deckY + 0.02, z - 0.35 )
        };
        kit.add( "fittings", tube( rope, 0.009, 48, 4 ), OC( 0xe4c235, 0.8, 0, 1 ) );
    }

    inline Geometry coil( double cx, double cy, double cz, int turns, double radius, double ropeR, double seed )
    {
        std::vector<V3> pts;
        const int perTurn = 12;
        const int n = turns * perTurn;
        for ( int k = 0; k <= n; ++k )
        {
            const double f = (double)k / n;
            const double a = (double)k / perTurn * PI * 2 + seed;
            const double r = radius * ( 1 - 0.12 * f ) + 0.012 * std::sin( k * 0.9 + seed * 3 );
            const double y = cy + ropeR + f * turns * ropeR * 1.35 + 0.004 * std::sin( k * 1.7 + seed );
            pts.push_back( V3( cx + std::cos( a ) * r, y, cz + std::sin( a ) * r ) );
        }
        const V3 last = pts.back();
        pts.push_back( V3( last.x * 0.7 + cx * 0.3 + 0.12, last.y - 0.01, last.z + 0.2 ) );
        pts.push_back( V3( last.x + 0.35, cy + ropeR, last.z + 0.4 ) );
        return tube( pts, ropeR, turns * 21 + 10, 4 );
    }

    inline void buildCoils( GeoKit& kit, HullLines& L )
    {
        kit.add( "fittings", coil( -0.5, L.deckY, -2.15, 5, 0.22, 0.011, 0.3 ), OC( 0xe4c235, 0.8, 0, 1 ) );
        const double topTrap = L.deckY + 0.03 + trapDef().H + 0.012;
        kit.add( "fittings", coil( -0.68, topTrap, -3.2, 4, 0.19, 0.01, 1.7 ), OC( 0x2f6f4f, 0.8, 0, 1 ) );
    }

    inline void buildBuoys( GeoKit& kit, HullLines& L )
    {
        const double place[2][5] = {
            { -0.2, L.deckY + 0.075, -2.75, PI / 2, 0.4 },
            { 0.12, L.deckY + 0.075, -3.0, PI / 2, -0.9 }
        };
        for ( const auto& pl : place )
        {
            const Mat4 m = mat4( pl[0], pl[1], pl[2], pl[3], pl[4], 0, 1, 1, 1, 1 ); // order 'YXZ'
            for ( GeoOpts& b : buoyGeometry( std::vector<uint32_t>(), 0.3 ) )
            {
                b.g.translate( 0, -0.23, 0 );
                b.g.applyMatrix4( m );
                kit.add( "fittings", b.g, b.opts );
            }
        }
    }

    inline void buildFenders( GeoKit& kit, HullLines& L )
    {
        const std::vector<V2> prof = { V2( 0, 0 ), V2( 0.03, 0.004 ), V2( 0.055, 0.016 ), V2( 0.07, 0.04 ), V2( 0.075, 0.07 ),
                                       V2( 0.075, 0.43 ), V2( 0.07, 0.46 ), V2( 0.055, 0.484 ), V2( 0.03, 0.496 ), V2( 0, 0.5 ) };
        for ( const auto& F : fenders() )
        {
            const double s = F[0], z = F[1];
            const double yTop = 0.86;
            const double hullX = L.hullXAt( z, yTop - 0.05 );
            const double fx = s * ( hullX + 0.08 );
            Geometry f = lathe( prof, 12 );
            f.translate( fx, yTop - 0.5, z );
            kit.add( "fittings", f, OC( 0x1d3a66, 0.45 ) );
            Geometry eye = torus( 0.018, 0.006, 5, 10 );
            eye.translate( fx, yTop + 0.018, z );
            kit.add( "fittings", eye, OC( 0x1d3a66, 0.45 ) );
            const double t = L.tAtSheerZ( z );
            const double ys = L.sheerY( t ) + 0.05;
            const double xo = s * ( L.sheerX( t ) + 0.01 ), xi = s * ( L.sheerX( t ) - L.shell - 0.05 );
            const std::vector<V3> line = {
                V3( fx, yTop + 0.03, z ), V3( fx - s * 0.01, ( yTop + ys ) / 2, z ), V3( xo, ys, z ),
                V3( ( xo + xi ) / 2, ys + 0.012, z ), V3( xi, ys - 0.03, z )
            };
            kit.add( "fittings", tube( line, 0.006, 16, 4 ), OC( 0xf0efe8, 0.8, 0, 1 ) );
        }
    }

    inline std::vector<Geometry> cleat( const V3& pos, double yaw, double len = 0.2 )
    {
        std::vector<Geometry> parts;
        Geometry horn = cylinder( 0.011, 0.011, len * 0.7, 8 );
        horn.applyMatrix4( mat4( 0, 0.045, 0, PI / 2, 0, 0 ) );
        parts.push_back( horn );
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            Geometry tipC = cylinder( 0.006, 0.011, len * 0.15, 8 );
            tipC.applyMatrix4( mat4( 0, 0.045, s * len * 0.425, s * PI / 2, 0, 0 ) );
            parts.push_back( tipC );
            Geometry foot = cylinder( 0.013, 0.018, 0.045, 8 );
            foot.translate( 0, 0.0225, s * len * 0.22 );
            parts.push_back( foot );
        }
        const Mat4 m = mat4( pos.x, pos.y, pos.z, 0, yaw, 0 );
        for ( Geometry& p : parts ) p.applyMatrix4( m );
        return parts;
    }

    inline void buildCleats( GeoKit& kit, HullLines& L )
    {
        const Opts STAINLESS = OC( palette().stainless, 0.22, 1 );
        std::vector<Geometry> list;
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            for ( double z : { -3.6, -1.35 } )
            {
                const double t = L.tAtSheerZ( z );
                std::vector<Geometry> c = cleat( V3( s * ( L.sheerX( t ) - 0.04 ), L.sheerY( t ) + 0.048, z ), 0 );
                list.insert( list.end(), c.begin(), c.end() );
            }
        }
        const double tb = L.tAtSheerZ( 3.35 );
        std::vector<Geometry> c = cleat( V3( 0, foredeckY( L, tb, 0 ), 3.35 ), PI / 2, 0.24 );
        list.insert( list.end(), c.begin(), c.end() );
        for ( const Geometry& g : list ) kit.add( "fittings", g, STAINLESS );
    }

    inline void buildBow( GeoKit& kit, HullLines& L )
    {
        const Opts STAINLESS = OC( palette().stainless, 0.22, 1 );
        const Opts GALV = OC( 0xa3a7ab, 0.35, 1 );
        const Opts BLACK = OC( 0x1a1b1d, 0.55 );
        const double yTip = L.sheerY( 1 );
        Geometry head = roundedBox( 0.09, 0.05, 0.3, 0.015, 2 );
        head.translate( 0, yTip + 0.03, L.zBow - 0.08 );
        kit.add( "fittings", head, STAINLESS );
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            Geometry cheek = box( 0.008, 0.07, 0.16 );
            cheek.translate( s * 0.04, yTip + 0.08, L.zBow + 0.02 );
            kit.add( "fittings", cheek, STAINLESS );
        }
        Geometry roller = cylinder( 0.03, 0.03, 0.07, 12 );
        roller.applyMatrix4( mat4( 0, yTip + 0.085, L.zBow + 0.07, 0, 0, PI / 2 ) );
        kit.add( "fittings", roller, BLACK );
        const V3 sa( 0, yTip + 0.1, L.zBow - 0.45 ), sb( 0, yTip + 0.12, L.zBow + 0.13 );
        kit.add( "fittings", rod( sa, sb, 0.017, 8 ), GALV );
        Geometry knuckle = cylinder( 0.025, 0.025, 0.07, 10 );
        knuckle.applyMatrix4( mat4( sb.x, sb.y, sb.z, 0, 0, PI / 2 ) );
        kit.add( "fittings", knuckle, GALV );
        const V3 plowDir = V3( 0, -0.85, -0.4 ).normalize();
        Geometry plow = ConeGeometry( 0.12, 0.34, 4 );
        plow.rotateY( PI / 4 );
        plow.scale( 1, 1, 0.38 );
        plow.applyMatrix4( alignY( sb.clone().add( V3( 0, -0.02, 0.02 ) ).addScaledVector( plowDir, 0.17 ), plowDir ) );
        kit.add( "fittings", plow, GALV );
        const double t = L.tAtSheerZ( L.zBow - 0.75 );
        const double pipeY = foredeckY( L, t, 0 );
        Geometry dp = cylinder( 0.035, 0.045, 0.04, 14 );
        dp.translate( 0, pipeY + 0.02, L.zBow - 0.75 );
        kit.add( "fittings", dp, STAINLESS );
        kit.add( "fittings", tube( { sa, V3( 0, lerp( sa.y, pipeY, 0.6 ) + 0.03, L.zBow - 0.6 ), V3( 0, pipeY + 0.04, L.zBow - 0.75 ) }, 0.012, 10, 5 ), GALV );
    }

    inline void buildContainers( GeoKit& kit, HullLines& L )
    {
        Geometry tote = CylinderGeometry( 0.43, 0.37, 0.36, 4, 1 );
        tote.rotateY( PI / 4 );
        tote.scale( 1, 1, 0.62 );
        tote.translate( -0.72, L.deckY + 0.18, -1.45 );
        kit.add( "fittings", tote, OC( 0x2a64b0, 0.55 ) );
        Geometry bait = box( 0.52, 0.02, 0.33 );
        bait.translate( -0.72, L.deckY + 0.352, -1.45 );
        kit.add( "fittings", bait, OC( 0x5a2c22, 0.35 ) );
        const double bx = 0.86, bz = -0.8;
        Geometry barrel = cylinder( 0.26, 0.26, 0.78, 20 );
        barrel.translate( bx, L.deckY + 0.39, bz );
        kit.add( "fittings", barrel, OC( 0x1f5ea6, 0.5 ) );
        for ( double y : { 0.26, 0.52 } )
        {
            Geometry rib = torus( 0.262, 0.012, 5, 24 );
            rib.applyMatrix4( mat4( bx, L.deckY + y, bz, PI / 2, 0, 0 ) );
            kit.add( "fittings", rib, OC( 0x1f5ea6, 0.5 ) );
        }
        Geometry lid = cylinder( 0.27, 0.27, 0.03, 20 );
        lid.translate( bx, L.deckY + 0.795, bz );
        kit.add( "fittings", lid, OC( 0x1b4f8c, 0.5 ) );
    }

    struct FlagDef { double w = 0.5, h = 0.33; };
    inline const FlagDef& flagDef() { static FlagDef f; return f; }

    inline void buildStern( GeoKit& kit, HullLines& L, V3& flagPivot )
    {
        const Opts STAINLESS = OC( palette().stainless, 0.22, 1 );
        const Opts BLACK = OC( 0x1a1b1d, 0.55 );
        const double y0 = L.sheerY( 0 ) + 0.045;
        Geometry base = cylinder( 0.03, 0.035, 0.03, 12 );
        base.translate( 0, y0 + 0.015, L.zAft + 0.03 );
        kit.add( "fittings", base, BLACK );
        Geometry lens = cylinder( 0.025, 0.025, 0.05, 12 );
        lens.translate( 0, y0 + 0.055, L.zAft + 0.03 );
        kit.add( "glow", lens, OC( 0xfff3dc, 0.2, 0, 0 ) );
        Geometry cap = cylinder( 0.03, 0.028, 0.012, 12 );
        cap.translate( 0, y0 + 0.086, L.zAft + 0.03 );
        kit.add( "fittings", cap, BLACK );
        const double sx = - ( L.sheerX( 0.02 ) - 0.08 ), sz = L.zAft + 0.14;
        const double top = y0 + 1.0;
        kit.add( "fittings", rod( V3( sx, y0 - 0.02, sz ), V3( sx, top, sz ), 0.014, 8, 0.01 ), OC( 0xf1efe8, 0.3 ) );
        Geometry finial = sphere( 0.02, 8, 6 );
        finial.translate( sx, top + 0.015, sz );
        kit.add( "fittings", finial, OC( 0xc8a050, 0.25, 1 ) );
        Geometry socket = cylinder( 0.022, 0.026, 0.06, 10 );
        socket.translate( sx, y0 + 0.01, sz );
        kit.add( "fittings", socket, STAINLESS );

        const FlagDef& FLAG = flagDef();
        const int nu = 12, nv = 6;
        std::vector<float> pos, uvs;
        std::vector<uint32_t> idx;
        for ( int j = 0; j <= nv; ++j )
            for ( int i = 0; i <= nu; ++i )
            {
                const double u = (double)i / nu, v = (double)j / nv;
                pos.push_back( (float)sx ); pos.push_back( (float)( top - 0.03 - FLAG.h + v * FLAG.h ) ); pos.push_back( (float)( sz - u * FLAG.w ) );
                uvs.push_back( (float)u ); uvs.push_back( (float)v );
            }
        for ( int j = 0; j < nv; ++j )
            for ( int i = 0; i < nu; ++i )
            {
                const uint32_t a = (uint32_t)( j * ( nu + 1 ) + i ), b = a + 1;
                const uint32_t c = a + (uint32_t)nu + 2, d = a + (uint32_t)nu + 1;
                idx.push_back( a ); idx.push_back( b ); idx.push_back( c );
                idx.push_back( a ); idx.push_back( c ); idx.push_back( d );
            }
        for ( int flip = 0; flip < 2; ++flip )
        {
            Geometry g;
            g.pos = pos; g.uv = uvs; g.hasUv = true;
            g.index = idx;
            if ( flip )
            {
                for ( size_t k = 0; k < g.index.size(); k += 3 ) std::swap( g.index[k], g.index[k + 2] );
            }
            g.computeVertexNormals();
            auxVertices( g, [&]( const V3&, int k ) {
                return std::array<double,4>{ 0.7, 0, 2, uvs[(size_t)k * 2] };
            } );
            Opts o = OC( 0xffffff );
            o.rough = 0.5; o.metal = 0; o.pattern = 0; o.anim = 0;
            kit.add( "fittings", g, o );
        }
        flagPivot = V3( sx, 0, sz );
    }

    inline void buildDeckGear( GeoKit& kit, HullLines& L, V3& flagPivot )
    {
        buildTraps( kit, L );
        buildHauler( kit, L );
        buildCoils( kit, L );
        buildBuoys( kit, L );
        buildFenders( kit, L );
        buildCleats( kit, L );
        buildBow( kit, L );
        buildContainers( kit, L );
        buildStern( kit, L, flagPivot );
    }


    // ---------------------------------------------------------------- Wheelhouse
    struct HouseDef
    {
        double wallT = 0.045;
        double wsBottomY = 1.48;
        double wsTopY = 2.24;
        double roofUnderY = 2.31;
        double roofZ0 = -0.95;
        double roofZ1 = 1.34;
        double winBottom = 1.56;
        double winTop = 2.12;
        struct Dash { double zFace = 0.98, yKnee = 1.08, zTop = 1.16, yTop = 1.4, zBack = 1.41, halfW = 1.1; };
        Dash dash;
        double helmX = -0.55;
        double seatZ = 0.22;
    };
    inline const HouseDef& house() { static HouseDef h; return h; }

    inline Opts optsStainless() { return OC( palette().stainless, 0.22, 1 ); }
    inline Opts optsBlackPlastic() { return OC( 0x1a1b1d, 0.55 ); }
    inline Opts optsWhitePaint() { return OC( 0xf1f0eb, 0.35 ); }
    inline Opts optsFrame() { return OC( 0xa4a8ab, 0.55, 1 ); }
    inline Opts optsVinyl() { return OC( 0x1f2a3a, 0.6 ); }

    inline double wsZ( HullLines& L, double y ) { return L.houseFront - ( y - house().wsBottomY ) * ( 0.25 / 0.76 ); }
    inline double wallX( HullLines& L, double z, double y ) { return houseHalfWidth( L, z ) - dmax( 0.0, y - 1.15 ) * 0.04; }
    inline double roofTopY( double x ) { return 2.375 + 0.035 * ( 1.0 - std::pow( x / 1.35, 2.0 ) ); }

    inline double area2( const std::vector<V2>& poly )
    {
        double a = 0;
        for ( size_t i = 0; i < poly.size(); ++i )
        {
            const V2& p = poly[i]; const V2& q = poly[( i + 1 ) % poly.size()];
            a += p.x * q.y - q.x * p.y;
        }
        return a;
    }
    inline std::vector<V2> offsetPoly( const std::vector<V2>& poly, double d )
    {
        const size_t n = poly.size();
        const bool ccw = area2( poly ) > 0;
        std::vector<std::array<double,4>> lines;
        for ( size_t i = 0; i < n; ++i )
        {
            const V2& a = poly[i]; const V2& b = poly[( i + 1 ) % n];
            const double ex = b.x - a.x, ey = b.y - a.y;
            const double l = std::hypot( ex, ey );
            double nx = ey / l, ny = -ex / l;
            if ( ! ccw ) { nx = -nx; ny = -ny; }
            lines.push_back( { a.x + nx * d, a.y + ny * d, ex, ey } );
        }
        std::vector<V2> out;
        for ( size_t i = 0; i < n; ++i )
        {
            const auto& l1 = lines[( i + n - 1 ) % n]; const auto& l2 = lines[i];
            const double den = l1[2] * l2[3] - l1[3] * l2[2];
            const double s = ( ( l2[0] - l1[0] ) * l2[3] - ( l2[1] - l1[1] ) * l2[2] ) / den;
            out.push_back( V2( l1[0] + l1[2] * s, l1[1] + l1[3] * s ) );
        }
        return out;
    }
    inline Geometry quad( const V3& a, const V3& b, const V3& c, const V3& d,
                          const std::array<double,8>& uvs = { 0, 0, 1, 0, 1, 1, 0, 1 } )
    {
        Geometry g;
        g.addPos( a.x, a.y, a.z ); g.addPos( b.x, b.y, b.z ); g.addPos( c.x, c.y, c.z ); g.addPos( d.x, d.y, d.z );
        g.addUV( uvs[0], uvs[1] ); g.addUV( uvs[2], uvs[3] ); g.addUV( uvs[4], uvs[5] ); g.addUV( uvs[6], uvs[7] );
        g.index.push_back( 0 ); g.index.push_back( 1 ); g.index.push_back( 2 );
        g.index.push_back( 0 ); g.index.push_back( 2 ); g.index.push_back( 3 );
        g.computeVertexNormals();
        return g;
    }
    inline std::vector<std::vector<V2>> sideWindowHoles( HullLines& L )
    {
        const HouseDef& H = house();
        const double y0 = H.winBottom, y1 = H.winTop;
        auto front = [&]( double y ) { return wsZ( L, y ) - 0.1; };
        std::vector<std::vector<V2>> holes;
        holes.push_back( { V2( 0.3, y0 ), V2( 0.78, y0 ), V2( 0.78, y1 ), V2( 0.3, y1 ) } );
        holes.push_back( { V2( 0.84, y0 ), V2( front( y0 ), y0 ), V2( front( y1 ), y1 ), V2( 0.84, y1 ) } );
        return holes;
    }

    inline void buildWalls( GeoKit& kit, HullLines& L )
    {
        const HouseDef& H = house();
        const double wallT = H.wallT, roofUnderY = H.roofUnderY;
        const double z0 = L.houseBack, z1 = L.houseFront;
        std::vector<V2> outline;
        const int NB = 8;
        for ( int i = 0; i <= NB; ++i )
        {
            const double z = lerp( z0, z1, (double)i / NB );
            outline.push_back( V2( z, L.sheerY( L.tAtSheerZ( z ) ) ) );
        }
        outline.push_back( V2( z1, H.wsBottomY ) );
        outline.push_back( V2( wsZ( L, roofUnderY ), roofUnderY ) );
        outline.push_back( V2( z0, roofUnderY ) );
        const std::vector<std::vector<V2>> holes = sideWindowHoles( L );

        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            const SlabMap map = [&, s]( double u, double v, int side ) {
                return V3( s * ( wallX( L, u, v ) - side * wallT ), v, u );
            };
            Geometry wall = slab( outline, holes, map );
            auxVertices( wall, [&, s]( const V3& p, int ) {
                return std::array<double,4>{ std::fabs( p.x ) < wallX( L, p.z, p.y ) - wallT * 0.5 ? 0.5 : 0.3, 0,
                                             std::fabs( p.x ) < wallX( L, p.z, p.y ) - wallT * 0.5 ? 2.0 : 0.0, 0 };
            } );
            kit.add( "gelcoat", wall, OC( palette().gelcoat ) );

            for ( const auto& h : holes )
            {
                const std::vector<V2> outer = offsetPoly( h, 0.024 );
                const SlabMap fmap = [&, s]( double u, double v, int side ) {
                    return V3( s * ( wallX( L, u, v ) + 0.008 - side * ( wallT + 0.016 ) ), v, u );
                };
                kit.add( "fittings", slab( outer, std::vector<std::vector<V2>>{ offsetPoly( h, -0.006 ) }, fmap ), optsFrame() );

                const SlabMap gmap = [&, s]( double u, double v, int side ) {
                    return V3( s * ( wallX( L, u, v ) + 0.004 - side * ( wallT + 0.008 ) ), v, u );
                };
                kit.add( "fittings", slab( offsetPoly( h, -0.005 ), std::vector<std::vector<V2>>{ offsetPoly( h, -0.014 ) }, gmap ),
                         OC( 0x0e0f10, 0.8 ) );

                const std::vector<V2> ring = offsetPoly( h, 0.011 );
                for ( size_t i = 0; i < ring.size(); ++i )
                {
                    const V2& a = ring[i]; const V2& b = ring[( i + 1 ) % ring.size()];
                    const double len = std::hypot( b.x - a.x, b.y - a.y );
                    const int n = (int)dmax( 2.0, jsRound( len / 0.075 ) );
                    for ( int k = 0; k < n; ++k )
                    {
                        const double u = lerp( a.x, b.x, (double)( k + 0.5 ) / n ), v = lerp( a.y, b.y, (double)( k + 0.5 ) / n );
                        const double xr = s * ( wallX( L, u, v ) + 0.008 - ( wallT + 0.016 ) - 0.001 );
                        Geometry rv = cylinder( 0.0045, 0.0045, 0.003, 6 );
                        rv.applyMatrix4( mat4( xr, v, u, 0, 0, PI / 2 ) );
                        kit.add( "fittings", rv, OC( 0xc9ccd0, 0.35, 1 ) );
                    }
                }
            }
            const double lz = 0.81, ly = 1.84;
            Geometry lb = box( 0.02, 0.06, 0.025 );
            lb.translate( s * ( wallX( L, lz, ly ) - wallT - 0.012 ), ly, lz );
            kit.add( "fittings", lb, optsBlackPlastic() );
        }

        const double tF = L.tAtSheerZ( L.houseFront );
        const double hw = houseHalfWidth( L, L.houseFront );
        std::vector<V2> cOutline;
        for ( int i = 0; i <= 10; ++i )
        {
            const double x = lerp( -hw, hw, (double)i / 10 );
            cOutline.push_back( V2( x, foredeckY( L, tF, x ) - 0.012 ) );
        }
        cOutline.push_back( V2( hw, H.wsBottomY ) );
        cOutline.push_back( V2( -hw, H.wsBottomY ) );
        Geometry coaming = slab( cOutline, [&]( double u, double v, int side ) {
            return V3( u, v, L.houseFront - side * 0.04 );
        } );
        auxVertices( coaming, [&]( const V3& p, int ) {
            return std::array<double,4>{ p.z < L.houseFront - 0.02 ? 0.5 : 0.3, 0, p.z < L.houseFront - 0.02 ? 2.0 : 0.0, 0 };
        } );
        kit.add( "gelcoat", coaming, OC( palette().gelcoat ) );
    }

    inline V3 applyAxisAngleV( const V3& v, const V3& axis, double angle )
    {
        Quat q; q.setFromAxisAngle( axis, angle );
        const double vx = v.x, vy = v.y, vz = v.z, qx = q.x, qy = q.y, qz = q.z, qw = q.w;
        const double tx = 2 * ( qy * vz - qz * vy ), ty = 2 * ( qz * vx - qx * vz ), tz = 2 * ( qx * vy - qy * vx );
        V3 out;
        out.x = vx + qw * tx + qy * tz - qz * ty;
        out.y = vy + qw * ty + qz * tx - qx * tz;
        out.z = vz + qw * tz + qx * ty - qy * tx;
        return out;
    }

    inline void buildWindshield( GeoKit& kit, HullLines& L )
    {
        const HouseDef& H = house();
        V3 rake = V3( 0, 0.76, -0.25 ).normalize();
        V3 normal = V3( 0, 0.25, 0.76 ).normalize();
        const V3 base( 0, H.wsBottomY, L.houseFront );
        const double vTop = ( H.roofUnderY - H.wsBottomY ) / rake.y;
        auto at = [&]( double u, double v ) { return base.clone().addScaledVector( rake, v ).setX( u ); };
        auto halfAt = [&]( double v ) { const V3 p = at( 0, v ); return wallX( L, p.z, p.y ); };
        const double xb = halfAt( 0 ), xt = halfAt( vTop );
        std::vector<V2> outline = { V2( -xb, 0 ), V2( xb, 0 ), V2( xt, vTop ), V2( -xt, vTop ) };
        const double v0 = 0.07, v1 = 0.75;
        std::vector<std::vector<V2>> holes;
        holes.push_back( { V2( -0.36, v0 ), V2( 0.36, v0 ), V2( 0.36, v1 ), V2( -0.36, v1 ) } );
        holes.push_back( { V2( 0.42, v0 ), V2( halfAt( v0 ) - 0.09, v0 ), V2( halfAt( v1 ) - 0.09, v1 ), V2( 0.42, v1 ) } );
        holes.push_back( { V2( -0.42, v0 ), V2( -0.42, v1 ), V2( -halfAt( v1 ) + 0.09, v1 ), V2( -halfAt( v0 ) + 0.09, v0 ) } );
        const double T = 0.05;
        const SlabMap map = [&]( double u, double v, int side ) { return at( u, v ).addScaledVector( normal, -side * T ); };
        kit.add( "gelcoat", slab( outline, holes, map ), OC( palette().gelcoat, 0.3 ) );
        for ( const auto& h : holes )
        {
            const std::vector<V2> outer = offsetPoly( h, 0.022 );
            const SlabMap fmap = [&]( double u, double v, int side ) {
                return at( u, v ).addScaledVector( normal, 0.008 - side * ( T + 0.016 ) );
            };
            kit.add( "fittings", slab( outer, std::vector<std::vector<V2>>{ offsetPoly( h, -0.006 ) }, fmap ), optsFrame() );
        }
        const double wiper[2][2] = { { 0.0, 0.25 }, { -0.72, 0.2 } };
        for ( const auto& w : wiper )
        {
            const V3 pivot = at( w[0], v0 + 0.03 ).addScaledVector( normal, 0.012 );
            const V3 dir = applyAxisAngleV( rake, normal, w[1] );
            Geometry blade = rod( pivot, pivot.clone().addScaledVector( dir, 0.52 ), 0.006, 5 );
            kit.add( "fittings", blade, optsBlackPlastic() );
            kit.add( "fittings", rod( pivot.clone().addScaledVector( normal, -0.01 ), pivot.clone().addScaledVector( normal, 0.012 ), 0.014, 8 ), optsBlackPlastic() );
        }
    }

    inline double roofHalf( HullLines& L, double z )
    {
        const HouseDef& H = house();
        const double zc = dmin( dmax( z, L.houseBack ), 1.18 );
        double hw = wallX( L, zc, H.roofUnderY ) + 0.09;
        const double rc = 0.22;
        const double d = dmin( z - H.roofZ0, H.roofZ1 - z );
        if ( d < rc ) hw -= rc - std::sqrt( dmax( 0.0, rc * rc - std::pow( rc - d, 2.0 ) ) );
        return hw;
    }
    inline void metricUV( Geometry& g, const std::function<std::array<double,2>( const V3& )>& fn )
    {
        g.uv.assign( (size_t)g.vcount() * 2, 0.0f );
        g.hasUv = true;
        for ( int i = 0; i < g.vcount(); ++i )
        {
            const std::array<double,2> t = fn( g.getPos( i ) );
            g.uv[(size_t)i * 2] = (float)t[0];
            g.uv[(size_t)i * 2 + 1] = (float)t[1];
        }
    }

    inline void buildRoof( GeoKit& kit, HullLines& L )
    {
        const HouseDef& H = house();
        const double yb = H.roofUnderY;
        const int N = 22;
        std::vector<double> zs;
        for ( int i = 0; i <= N; ++i )
        {
            const double f = (double)i / N;
            const double g = 0.5 - 0.5 * std::cos( PI * f );
            zs.push_back( lerp( H.roofZ0, H.roofZ1, lerp( f, g, 0.6 ) ) );
        }
        for ( double zw : { L.houseBack, L.houseFront } )
            for ( double dz : { -0.012, 0.012 } )
            {
                const double z = zw + dz;
                if ( z > H.roofZ0 + 0.02 && z < H.roofZ1 - 0.02 ) zs.push_back( z );
            }
        std::sort( zs.begin(), zs.end() );
        std::vector<std::vector<V3>> profiles;
        for ( double z : zs )
        {
            const double hw = roofHalf( L, z );
            const double wIn = wallX( L, dmin( dmax( z, L.houseBack ), L.houseFront ), yb ) - H.wallT;
            const double half[13][2] = {
                { 0, yb }, { wIn * 0.5, yb }, { wIn - 0.01, yb }, { wIn + 0.01, yb }, { hw - 0.03, yb },
                { hw - 0.008, yb + 0.008 }, { hw, yb + 0.025 }, { hw - 0.004, roofTopY( hw ) - 0.012 },
                { hw - 0.02, roofTopY( hw ) }, { hw * 0.75, roofTopY( hw * 0.75 ) }, { hw * 0.5, roofTopY( hw * 0.5 ) },
                { hw * 0.25, roofTopY( hw * 0.25 ) }, { 0, roofTopY( 0 ) }
            };
            std::vector<V3> loop;
            for ( const auto& p : half ) loop.push_back( V3( p[0], p[1], z ) );
            for ( int k = 11; k >= 1; --k ) loop.push_back( V3( -half[k][0], half[k][1], z ) );
            profiles.push_back( loop );
        }
        const int N2 = (int)profiles.size() - 1;
        Geometry g = loft( profiles, true );
        orientOutward( g, []( const V3& p ) { return V3( p.x, p.y - 2.345, 0 ); }, V3( 0, 1, 0 ) );
        metricUV( g, []( const V3& p ) { return std::array<double,2>{ p.x, p.z }; } );
        auxVertices( g, [&]( const V3& p, int ) -> std::array<double,4> {
            if ( p.y > yb + 0.03 ) return { 0.35, 0, 1, 0 };
            const bool inside = p.z > L.houseBack && p.z < L.houseFront &&
                                std::fabs( p.x ) < wallX( L, dmin( dmax( p.z, L.houseBack ), L.houseFront ), yb ) - H.wallT;
            return { 0.35, 0, inside ? 3.0 : 0.0, 0 };
        } );
        kit.add( "gelcoat", g, OC( palette().gelcoat ) );
        kit.add( "gelcoat", fanCap( profiles[0], V3( 0, 0, -1 ) ), OC( palette().gelcoat, 0.3 ) );
        kit.add( "gelcoat", fanCap( profiles[(size_t)N2], V3( 0, 0, 1 ) ), OC( palette().gelcoat, 0.3 ) );

        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            const double x = s * 1.1;
            const double y = roofTopY( 1.1 ) + 0.07;
            kit.add( "fittings", rod( V3( x, y, -0.7 ), V3( x, y, 0.95 ), 0.013, 8 ), optsStainless() );
            for ( double z : { -0.7, -0.12, 0.45, 0.95 } )
                kit.add( "fittings", rod( V3( x, roofTopY( 1.1 ) - 0.01, z ), V3( x, y, z ), 0.011, 6 ), optsStainless() );
        }
    }

    struct BoatParts
    {
        V3 wheelCenter, wheelAxis, throttlePivot, radarPivot, flagPivot;
    };


    struct PanelFrame
    {
        V3 along, normal;
        V2 B, C;
        double length = 0, angle = 0;
        V3 at( double x, double f ) const { return V3( x, lerp( B.y, C.y, f ), lerp( B.x, C.x, f ) ); }
    };
    inline PanelFrame panelFrame()
    {
        const HouseDef& H = house();
        const auto& d = H.dash;
        PanelFrame pf;
        pf.B = V2( d.zFace, d.yKnee ); pf.C = V2( d.zTop, d.yTop );
        V2 dir = pf.C.clone().sub( pf.B ).normalize();
        pf.along = V3( 0, dir.y, dir.x );
        pf.normal = V3( 0, dir.x, -dir.y );
        pf.length = pf.B.distanceTo( pf.C );
        pf.angle = std::atan2( dir.x, dir.y );
        return pf;
    }

    inline void buildConsole( GeoKit& kit, HullLines& L, BoatParts& parts )
    {
        const HouseDef& H = house();
        const auto& d = H.dash;
        const double corners[5][2] = { { d.zFace, L.deckY }, { d.zFace, d.yKnee }, { d.zTop, d.yTop }, { d.zBack, d.yTop }, { d.zBack, L.deckY } };
        std::vector<V2> outline;
        for ( int i = 0; i < 5; ++i )
        {
            const auto& a = corners[i]; const auto& b = corners[( i + 1 ) % 5];
            for ( int k = 0; k < 6; ++k ) outline.push_back( V2( lerp( a[0], b[0], (double)k / 6 ), lerp( a[1], b[1], (double)k / 6 ) ) );
        }
        auto endX = [&]( double z, double y ) {
            return dmin( d.halfW, L.halfBreadth( L.tAtSheerZ( z ), dmin( y, L.sheerY( L.tAtSheerZ( z ) ) ) ) - L.shell - 0.004 );
        };
        Geometry body = slab( outline, [&]( double u, double v, int side ) {
            return V3( ( side ? -1.0 : 1.0 ) * endX( u, v ), v, u );
        } );
        auxVertices( body, []( const V3&, int ) { return std::array<double,4>{ 0.5, 0, 2, 0 }; } );
        kit.add( "gelcoat", body, OC( palette().gelcoat ) );

        Geometry top = box( d.halfW * 2 - 0.01, 0.01, d.zBack - d.zTop );
        top.translate( 0, d.yTop + 0.005, ( d.zBack + d.zTop ) / 2 );
        kit.add( "gelcoat", top, OC( 0x2a2c2f, 0.85 ) );

        const PanelFrame pf = panelFrame();
        Geometry panel = box( d.halfW * 2 - 0.04, pf.length - 0.02, 0.012 );
        panel.applyMatrix4( mat4( 0, 0, 0, pf.angle, 0, 0 ) );
        {
            const V3 p = pf.at( 0, 0.5 ).addScaledVector( pf.normal, 0.004 );
            panel.translate( p.x, p.y, p.z );
        }
        kit.add( "fittings", panel, OC( 0x1d1f22, 0.7, 0, 4 ) );

        Geometry fr = box( d.halfW * 2 - 0.02, 0.03, 0.022 );
        fr.translate( 0, d.yTop + 0.02, d.zTop + 0.011 );
        kit.add( "wood", fr, OR( 0.3 ) );

        const double gauges[5][2] = { { -0.76, 0.72 }, { -0.34, 0.72 }, { -0.55, 0.9 }, { -0.12, 0.5 }, { 0.02, 0.5 } };
        for ( const auto& gg : gauges )
        {
            const V3 c = pf.at( gg[0], gg[1] ).addScaledVector( pf.normal, 0.012 );
            Mat4 m; m.makeBasis( V3( -1, 0, 0 ), pf.along, pf.normal ).setPosition( c );
            Geometry bezel = torus( 0.043, 0.006, 4, 16 );
            bezel.applyMatrix4( m );
            kit.add( "fittings", bezel, optsStainless() );
            Geometry dial = CircleGeometry( 0.042, 20 );
            Mat4 dm; dm.makeBasis( V3( -1, 0, 0 ), pf.along, pf.normal ).setPosition( c.clone().addScaledVector( pf.normal, 0.001 ) );
            dial.applyMatrix4( dm );
            kit.add( "glow", dial, OC( 0xffffff, 0.2, 0, 3 ) );
        }

        const V3 sw = pf.at( 0.55, 0.45 ).addScaledVector( pf.normal, 0.012 );
        Mat4 swm; swm.makeBasis( V3( -1, 0, 0 ), pf.along, pf.normal ).setPosition( sw );
        Geometry swPlate = box( 0.34, 0.1, 0.008 );
        swPlate.applyMatrix4( swm );
        kit.add( "fittings", swPlate, OC( 0x2d3036, 0.5, 0, 4 ) );
        Geometry tape = box( 0.3, 0.014, 0.002 );
        {
            Mat4 tm; tm.makeBasis( V3( -1, 0, 0 ), pf.along, pf.normal )
                .setPosition( sw.clone().addScaledVector( pf.along, -0.038 ).addScaledVector( pf.normal, 0.005 ) );
            tape.applyMatrix4( tm );
        }
        kit.add( "fittings", tape, OC( 0xffffff, 0.5, 0, 8 ) );
        for ( int i = 0; i < 6; ++i )
        {
            Geometry r = box( 0.03, 0.045, 0.015 );
            {
                Mat4 rm; rm.makeBasis( V3( -1, 0, 0 ), pf.along, pf.normal )
                    .setPosition( sw.clone().add( V3( -0.13 + i * 0.052, 0, 0 ) ).addScaledVector( pf.normal, 0.008 ) );
                r.applyMatrix4( rm );
            }
            kit.add( "fittings", r, OC( 0x111214, 0.4 ) );
            Geometry led = box( 0.008, 0.008, 0.004 );
            {
                Mat4 lm; lm.makeBasis( V3( -1, 0, 0 ), pf.along, pf.normal )
                    .setPosition( sw.clone().add( V3( -0.13 + i * 0.052, 0, 0 ) ).addScaledVector( pf.along, 0.035 ).addScaledVector( pf.normal, 0.006 ) );
                led.applyMatrix4( lm );
            }
            kit.add( "glow", led, OC( i % 3 == 0 ? 0x33ff66 : 0xff5522, 0.3, 0, 6 ) );
        }

        const V3 hub = pf.at( H.helmX, 0.45 );
        const V3 center = hub.clone().addScaledVector( pf.normal, 0.14 );
        kit.add( "fittings", rod( hub.clone().addScaledVector( pf.normal, -0.01 ), center.clone().addScaledVector( pf.normal, -0.03 ), 0.02, 10 ), optsStainless() );
        Geometry helmBoss = cylinder( 0.05, 0.055, 0.025, 16 );
        helmBoss.applyMatrix4( alignY( hub.clone().addScaledVector( pf.normal, 0.008 ), pf.normal ) );
        kit.add( "fittings", helmBoss, OC( 0x2b2d30, 0.5 ) );
        parts.wheelCenter = center;
        parts.wheelAxis = pf.normal.clone().negate();

        const double tx = -0.93, tz = 1.24;
        Geometry tb = roundedBox( 0.1, 0.075, 0.15, 0.015, 1 );
        tb.translate( tx, d.yTop + 0.01 + 0.0375, tz );
        kit.add( "fittings", tb, optsBlackPlastic() );
        Geometry tp = box( 0.085, 0.004, 0.13 );
        tp.translate( tx, d.yTop + 0.01 + 0.077, tz );
        kit.add( "fittings", tp, optsStainless() );
        parts.throttlePivot = V3( tx, d.yTop + 0.09, tz );

        const double cx = H.helmX, cz = 1.3;
        Geometry cb = lathe( { V2( 0, 0 ), V2( 0.07, 0 ), V2( 0.072, 0.02 ), V2( 0.062, 0.045 ), V2( 0, 0.045 ) }, 20 );
        cb.translate( cx, d.yTop + 0.01, cz );
        kit.add( "fittings", cb, optsBlackPlastic() );
        Geometry card = cylinder( 0.05, 0.05, 0.01, 20 );
        card.translate( cx, d.yTop + 0.06, cz );
        kit.add( "fittings", card, OC( 0x2c2c2a, 0.5 ) );
        Geometry lubber = box( 0.004, 0.02, 0.008 );
        lubber.translate( cx, d.yTop + 0.07, cz + 0.045 );
        kit.add( "fittings", lubber, OC( 0xd0402a, 0.5 ) );
        Geometry dome = sphere( 0.058, 20, 8, 0, TAU, 0, PI / 2 );
        dome.translate( cx, d.yTop + 0.053, cz );
        kit.add( "glass", dome );

        const double screens[2][2] = { { -0.06, 1 }, { 0.38, 2 } };
        for ( const auto& sm : screens )
        {
            const double x = sm[0], mode = sm[1];
            const double tilt = 0.3;
            const double w = 0.36, h = 0.27;
            const Mat4 bodyM = mat4( x, d.yTop + 0.01 + h / 2 + 0.03, 1.29, tilt, 0, 0 );
            Geometry body2 = roundedBox( w, h, 0.07, 0.018, 1 );
            body2.applyMatrix4( bodyM );
            kit.add( "fittings", body2, optsBlackPlastic() );
            Geometry mount = box( 0.1, 0.05, 0.08 );
            mount.translate( x, d.yTop + 0.035, 1.3 );
            kit.add( "fittings", mount, optsBlackPlastic() );
            Geometry screen = PlaneGeometry( w - 0.05, h - 0.06 );
            { Mat4 r; r.makeRotationY( PI ); screen.applyMatrix4( r ); }
            screen.applyMatrix4( mat4( 0, 0.012, -0.037 ) );
            screen.applyMatrix4( bodyM );
            for ( int i = 0; i < screen.vcount(); ++i ) screen.uv[(size_t)i * 2] = (float)( 1.0 - (double)screen.uv[(size_t)i * 2] );
            kit.add( "glow", screen, OC( 0xffffff, 0.15, 0, mode ) );
        }

        const double oz = 1.02, oy = H.roofUnderY - 0.07;
        Geometry oc = roundedBox( 0.9, 0.13, 0.3, 0.02, 1 );
        oc.applyMatrix4( mat4( -0.15, oy, oz, -0.25, 0, 0 ) );
        kit.add( "fittings", oc, OC( 0x24262a, 0.6 ) );
        const Mat4 face = mat4( -0.15, oy, oz, -0.25, 0, 0 );
        Geometry vhf = box( 0.2, 0.06, 0.02 );
        { Mat4 t; t.makeTranslation( -0.18, 0, -0.155 ); vhf.applyMatrix4( t ); }
        vhf.applyMatrix4( face );
        kit.add( "fittings", vhf, OC( 0x111214, 0.4 ) );
        Geometry lcd = PlaneGeometry( 0.09, 0.03 );
        { Mat4 r; r.makeRotationY( PI ); lcd.applyMatrix4( r ); }
        { Mat4 t; t.makeTranslation( -0.2, 0.005, -0.168 ); lcd.applyMatrix4( t ); }
        lcd.applyMatrix4( face );
        kit.add( "glow", lcd, OC( 0x7dff9a, 0.2, 0, 6 ) );
        for ( double k : { -0.06, 0.1, 0.26 } )
        {
            Geometry knob = cylinder( 0.012, 0.012, 0.02, 10 );
            { Mat4 r; r.makeRotationX( PI / 2 ); knob.applyMatrix4( r ); }
            { Mat4 t; t.makeTranslation( k, 0, -0.16 ); knob.applyMatrix4( t ); }
            knob.applyMatrix4( face );
            kit.add( "fittings", knob, optsStainless() );
        }

        Geometry mic = roundedBox( 0.05, 0.08, 0.03, 0.01, 1 );
        mic.translate( -0.02, oy - 0.2, oz - 0.12 );
        kit.add( "fittings", mic, optsBlackPlastic() );
        kit.add( "fittings", tube( { V3( -0.05, oy - 0.04, oz - 0.15 ), V3( -0.08, oy - 0.1, oz - 0.14 ),
                                     V3( -0.04, oy - 0.14, oz - 0.13 ), V3( -0.02, oy - 0.16, oz - 0.12 ) }, 0.004, 16, 4 ), optsBlackPlastic() );

        Geometry dl = cylinder( 0.08, 0.085, 0.012, 20 );
        dl.translate( 0, H.roofUnderY - 0.006, 0.42 );
        kit.add( "glow", dl, OC( 0xffe6b8, 0.4, 0, 5 ) );

        Geometry door = box( 0.5, 0.62, 0.01 );
        door.translate( 0.55, 0.72, d.zFace - 0.004 );
        kit.add( "fittings", door, OC( 0x121315, 0.9 ) );
        const double doorFrame[4][4] = { { 0.56, 0.03, 0.55, 1.045 }, { 0.56, 0.03, 0.55, 0.395 }, { 0.03, 0.68, 0.285, 0.72 }, { 0.03, 0.68, 0.815, 0.72 } };
        for ( const auto& df : doorFrame )
        {
            Geometry b = box( df[0], df[1], 0.022 );
            b.translate( df[2], df[3], d.zFace - 0.011 );
            kit.add( "wood", b, OR( 0.3 ) );
        }
    }

    inline void buildSeating( GeoKit& kit, HullLines& L )
    {
        const HouseDef& H = house();
        const double x = H.helmX, z = H.seatZ, y0 = L.deckY;
        Geometry baseP = cylinder( 0.18, 0.19, 0.012, 20 );
        baseP.translate( x, y0 + 0.006, z );
        kit.add( "fittings", baseP, optsStainless() );
        kit.add( "fittings", rod( V3( x, y0, z ), V3( x, 0.92, z ), 0.042, 14 ), optsStainless() );
        Geometry ring = torus( 0.17, 0.011, 6, 28 );
        ring.applyMatrix4( mat4( x, 0.62, z, PI / 2, 0, 0 ) );
        kit.add( "fittings", ring, optsStainless() );
        for ( int i = 0; i < 3; ++i )
        {
            const double a = i * PI * 2 / 3 + 0.5;
            kit.add( "fittings", rod( V3( x + std::cos( a ) * 0.04, 0.62, z + std::sin( a ) * 0.04 ),
                                      V3( x + std::cos( a ) * 0.165, 0.62, z + std::sin( a ) * 0.165 ), 0.008, 6 ), optsStainless() );
        }
        Geometry pan = roundedBox( 0.44, 0.045, 0.4, 0.015, 1 );
        pan.translate( x, 0.94, z );
        kit.add( "fittings", pan, OC( 0x2b2e33, 0.5 ) );
        Geometry cushion = roundedBox( 0.46, 0.085, 0.42, 0.035, 1 );
        cushion.translate( x, 1.0, z );
        kit.add( "fittings", cushion, optsVinyl() );
        Geometry back = roundedBox( 0.44, 0.3, 0.075, 0.03, 1 );
        back.applyMatrix4( mat4( x, 1.22, z - 0.2, -0.17, 0, 0 ) );
        kit.add( "fittings", back, optsVinyl() );
        kit.add( "fittings", rod( V3( x, 0.96, z - 0.17 ), V3( x, 1.12, z - 0.2 ), 0.018, 8 ), optsStainless() );
        Geometry bench = roundedBox( 0.42, 0.4, 0.75, 0.02, 1 );
        bench.translate( 0.86, y0 + 0.2, 0.45 );
        kit.add( "gelcoat", bench, OC( palette().gelcoat, 0.35 ) );
        Geometry bc = roundedBox( 0.42, 0.07, 0.73, 0.03, 1 );
        bc.translate( 0.86, y0 + 0.435, 0.45 );
        kit.add( "fittings", bc, optsVinyl() );
    }

    inline double wallIn( HullLines& L, double s, double z, double y )
    {
        return s * ( wallX( L, z, y ) - house().wallT );
    }

    inline void buildCabinDetail( GeoKit& kit, HullLines& L )
    {
        const HouseDef& H = house();
        const auto& d = H.dash;
        const double y0 = L.deckY;
        const double yb = H.roofUnderY;
        auto hullIn = [&]( double z ) {
            return dmin( houseHalfWidth( L, z ) - H.wallT, L.halfBreadth( L.tAtSheerZ( z ), y0 ) - L.shell ) - 0.015;
        };

        std::vector<V2> soleOut;
        const double zA = L.houseBack - 0.02, zB = d.zFace - 0.005;
        for ( int i = 0; i <= 6; ++i )
        {
            const double z = lerp( zA, zB, (double)i / 6 );
            soleOut.push_back( V2( z, - hullIn( z ) ) );
        }
        for ( int i = 6; i >= 0; --i )
        {
            const double z = lerp( zA, zB, (double)i / 6 );
            soleOut.push_back( V2( z, hullIn( z ) ) );
        }
        SlabOpts soleOpts; soleOpts.back = false;
        Geometry sole = slab( soleOut, [&]( double u, double v, int side ) {
            return V3( v, y0 + 0.009 - side * 0.009, u );
        }, soleOpts );
        kit.add( "wood", sole, OC( 0xffffff, 0.5, 0, 2 ) );

        for ( double z : { -0.22, 0.26, 0.74 } )
        {
            const double w = 2 * ( wallX( L, z, yb ) - H.wallT ) - 0.02;
            Geometry b = box( 0.045, 0.016, w );
            b.applyMatrix4( mat4( 0, yb - 0.008, z, 0, PI / 2, 0 ) );
            kit.add( "wood", b, OR( 0.35 ) );
        }
        const double gy = yb - 0.06;
        kit.add( "wood", rod( V3( -0.32, gy, -0.2 ), V3( -0.32, gy, 0.9 ), 0.016, 10 ), OR( 0.35 ) );
        for ( double z : { -0.12, 0.35, 0.82 } )
            kit.add( "fittings", rod( V3( -0.32, gy, z ), V3( -0.32, yb - 0.004, z ), 0.011, 8 ), optsStainless() );

        for ( double z : { -0.3, 0.35, 0.95 } )
        {
            Geometry br = box( 0.36, 0.012, 0.03 );
            br.translate( 0.64, yb - 0.08, z );
            kit.add( "fittings", br, optsBlackPlastic() );
            for ( double x : { 0.48, 0.8 } )
                kit.add( "fittings", rod( V3( x, yb - 0.08, z ), V3( x, yb - 0.002, z ), 0.005, 6 ), optsStainless() );
        }
        const double rodX[3] = { 0.54, 0.64, 0.74 };
        const uint32_t rodCol[3] = { 0x1b1c1e, 0x2a3a52, 0x4a1f1a };
        const uint32_t reelCol[3] = { 0x8a8d91, 0xb89040, 0x2b2d30 };
        for ( int i = 0; i < 3; ++i )
        {
            const double x = rodX[i];
            const double y = yb - 0.066;
            const double z0 = -0.42 + i * 0.05, z1 = 1.12;
            kit.add( "fittings", rod( V3( x, y, z0 ), V3( x, y, z1 ), 0.007, 6, 0.0025 ), OC( rodCol[i], 0.3 ) );
            kit.add( "fittings", rod( V3( x, y, z0 ), V3( x, y, z0 + 0.24 ), 0.013, 8 ), OC( 0xb48a5c, 0.85 ) );
            Geometry reel = cylinder( 0.034, 0.034, 0.03, 12 );
            reel.applyMatrix4( mat4( x, y - 0.045, z0 + 0.3, 0, 0, PI / 2 ) );
            kit.add( "fittings", reel, OC( reelCol[i], 0.3, 1 ) );
            kit.add( "fittings", rod( V3( x, y - 0.012, z0 + 0.3 ), V3( x, y - 0.03, z0 + 0.3 ), 0.004, 5 ), OC( 0x2b2d30, 0.4 ) );
        }

        {
            const double z = 0.56, y = 1.33, x = wallIn( L, 1, z, y );
            Geometry pnl = box( 0.014, 0.22, 0.34 );
            pnl.translate( x - 0.007, y, z );
            kit.add( "fittings", pnl, OC( 0x3a3d42, 0.5, 0, 4 ) );
            for ( int r = 0; r < 2; ++r )
            {
                const double ry = y + 0.045 - r * 0.1;
                Geometry lt = box( 0.002, 0.014, 0.3 );
                lt.translate( x - 0.015, ry + 0.035, z );
                kit.add( "fittings", lt, OC( 0xffffff, 0.5, 0, 8 ) );
                for ( int k = 0; k < 8; ++k )
                {
                    Geometry bk = box( 0.016, 0.034, 0.02 );
                    bk.translate( x - 0.021, ry, z - 0.135 + k * 0.0386 );
                    kit.add( "fittings", bk, OC( 0x121314, 0.4 ) );
                    Geometry tog = box( 0.012, 0.012, 0.008 );
                    tog.translate( x - 0.034, ry + ( ( k * 7 + r * 3 ) % 5 == 0 ? -0.007 : 0.007 ), z - 0.135 + k * 0.0386 );
                    kit.add( "fittings", tog, OC( ( k * 7 + r * 3 ) % 5 == 0 ? 0xb02a22 : 0x1e1f21, 0.4 ) );
                }
            }
        }

        auto hang = [&]( double z, double yTop, uint32_t color, double scale ) {
            const double x = wallIn( L, 1, z, yTop );
            kit.add( "fittings", rod( V3( x, yTop + 0.02, z ), V3( x - 0.05, yTop + 0.04, z ), 0.006, 6 ), optsStainless() );
            const double prof[8][2] = { { 0.17, 0.0 }, { 0.2, 0.03 }, { 0.2, 0.3 }, { 0.21, 0.5 }, { 0.2, 0.56 }, { 0.12, 0.62 }, { 0.05, 0.66 }, { 0.001, 0.665 } };
            std::vector<V2> pp;
            for ( const auto& pr : prof ) pp.push_back( V2( pr[0] * scale, pr[1] * scale ) );
            Geometry g = lathe( pp, 20 );
            g.applyMatrix4( mat4( x - 0.06, yTop - 0.66 * scale, z, 0, 0, 0, 0.3, 1, 1 ) );
            kit.add( "fittings", g, OC( color, 0.6, 0, 9 ) );
            for ( int sd = -1; sd <= 1; sd += 2 )
            {
                const V3 sh( x - 0.07, yTop - 0.12 * scale, z + sd * 0.17 * scale );
                Geometry sleeve = tube( { sh, V3( x - 0.1, yTop - 0.3 * scale, z + sd * 0.2 * scale ),
                                          V3( x - 0.11, yTop - 0.52 * scale, z + sd * 0.16 * scale ) }, 0.045 * scale, 10, 8 );
                kit.add( "fittings", sleeve, OC( color, 0.6, 0, 9 ) );
            }
            Geometry hood = sphere( 0.1 * scale, 12, 8, 0, TAU, 0, PI * 0.6 );
            hood.applyMatrix4( mat4( x - 0.04, yTop - 0.03, z, 0.5, 0, 0, 0.5, 0.8, 1 ) );
            kit.add( "fittings", hood, OC( (uint32_t)C( color ).multiplyScalar( 0.85 ).getHex(), 0.6, 0, 9 ) );
        };
        hang( -0.12, 1.92, 0xe0a81c, 1.0 );
        hang( 0.14, 1.9, 0xe2531a, 0.8 );

        {
            const double z = -0.18, yb0 = y0 + 0.2, x = wallIn( L, -1, z, 0.8 );
            const double ex = x + 0.075;
            Geometry body = lathe( { V2( 0, 0 ), V2( 0.058, 0.0 ), V2( 0.062, 0.02 ), V2( 0.062, 0.3 ), V2( 0.05, 0.35 ),
                                     V2( 0.018, 0.37 ), V2( 0, 0.37 ) }, 18 );
            body.translate( ex, yb0, z );
            kit.add( "fittings", body, OC( 0xb3150f, 0.35 ) );
            Geometry valve = box( 0.03, 0.05, 0.05 );
            valve.translate( ex, yb0 + 0.39, z );
            kit.add( "fittings", valve, OC( 0x1a1a1a, 0.4 ) );
            kit.add( "fittings", rod( V3( ex, yb0 + 0.41, z ), V3( ex + 0.02, yb0 + 0.42, z + 0.09 ), 0.007, 6 ), OC( 0x8c8f93, 0.3, 1 ) );
            kit.add( "fittings", tube( { V3( ex, yb0 + 0.38, z + 0.02 ), V3( ex + 0.03, yb0 + 0.3, z + 0.07 ),
                                        V3( ex + 0.05, yb0 + 0.15, z + 0.06 ), V3( ex + 0.06, yb0 + 0.08, z + 0.03 ) }, 0.008, 12, 5 ), OC( 0x141414, 0.6 ) );
            for ( double h : { 0.12, 0.26 } )
            {
                Geometry strap = torus( 0.064, 0.004, 4, 20 );
                strap.applyMatrix4( mat4( ex, yb0 + h, z, PI / 2, 0, 0 ) );
                kit.add( "fittings", strap, optsStainless() );
            }
            Geometry plate = box( 0.006, 0.3, 0.07 );
            plate.translate( x + 0.003, yb0 + 0.19, z );
            kit.add( "fittings", plate, optsStainless() );
            Geometry lab = cylinder( 0.0625, 0.0625, 0.1, 18, 1, true, -0.9, 1.8 );
            lab.translate( ex, yb0 + 0.19, z );
            kit.add( "fittings", lab, OC( 0xffffff, 0.5, 0, 8 ) );
        }

        auto onWall = [&]( double s, double z, double y, double w, double h, double roll, const Opts& opts ) {
            Geometry q = PlaneGeometry( w, h );
            q.applyMatrix4( mat4( 0, 0, 0, 0, s > 0 ? -PI / 2 : PI / 2, 0 ) );
            { Mat4 r; r.makeRotationX( roll ); q.applyMatrix4( r ); }
            q.translate( 0, y, z );
            for ( int i = 0; i < q.vcount(); ++i )
                q.pos[(size_t)i * 3] = (float)( wallIn( L, s, q.getPos( i ).z, q.getPos( i ).y ) - s * 0.012 );
            q.computeVertexNormals();
            kit.add( "fittings", q, opts );
        };
        onWall( -1, 0.02, 1.47, 0.1, 0.13, 0.06, OC( 0xffffff, 0.3, 0, 7, 0.15 ) );
        onWall( -1, 0.15, 1.42, 0.12, 0.09, -0.1, OC( 0xffffff, 0.3, 0, 7, 0.7 ) );
        onWall( -1, 0.36, 1.36, 0.19, 0.25, 0.02, OC( 0xffffff, 0.9, 0, 5 ) );
        const double tapePos[2][2] = { { -0.09, 0.12 }, { 0.09, 0.12 } };
        for ( const auto& t : tapePos ) onWall( -1, 0.36 + t[0], 1.36 + t[1], 0.05, 0.018, 0.5, OC( 0xd8cfa8, 0.8 ) );

        {
            const double z = 0.85, y = 1.3, x = wallIn( L, -1, z, y ) + 0.035;
            kit.add( "fittings", rod( V3( x, y, z - 0.1 ), V3( x, y, z + 0.1 ), 0.02, 12 ), OC( 0xf2c21b, 0.45 ) );
            kit.add( "fittings", rod( V3( x, y, z + 0.1 ), V3( x, y, z + 0.13 ), 0.026, 12 ), OC( 0x1a1a1a, 0.4 ) );
            for ( double dz : { -0.06, 0.05 } )
            {
                Geometry clip = torus( 0.023, 0.003, 4, 12, PI * 1.3 );
                clip.applyMatrix4( mat4( x, y, z + dz, 0, PI / 2, -0.65 ) );
                kit.add( "fittings", clip, optsBlackPlastic() );
            }
        }

        {
            const double ytop = d.yTop + 0.01;
            const Mat4 m = mat4( 0.74, ytop + 0.004, 1.26, 0, 0.18, 0 );
            Geometry board = box( 0.23, 0.005, 0.31 );
            board.applyMatrix4( m );
            kit.add( "fittings", board, OC( 0x6b4a2b, 0.7 ) );
            Geometry paper = PlaneGeometry( 0.21, 0.28 );
            paper.applyMatrix4( mat4( 0, 0.0035, 0.012, -PI / 2, 0, 0 ) );
            paper.applyMatrix4( m );
            kit.add( "fittings", paper, OC( 0xffffff, 0.9, 0, 5 ) );
            Geometry clip = box( 0.08, 0.014, 0.03 );
            clip.applyMatrix4( mat4( 0, 0.008, 0.14 ) );
            clip.applyMatrix4( m );
            kit.add( "fittings", clip, optsStainless() );

            const double mx = -0.76, mz = 1.34;
            Geometry holder = torus( 0.05, 0.006, 6, 18 );
            holder.applyMatrix4( mat4( mx, ytop + 0.035, mz, PI / 2, 0, 0 ) );
            kit.add( "fittings", holder, optsBlackPlastic() );
            Geometry mug = cylinder( 0.042, 0.038, 0.095, 18, 1, true );
            mug.translate( mx, ytop + 0.048, mz );
            kit.add( "fittings", mug, OC( 0x1f4a3a, 0.25 ) );
            Geometry inner = cylinder( 0.039, 0.036, 0.09, 18, 1, true );
            inner.translate( mx, ytop + 0.05, mz );
            {
                for ( size_t i = 0; i < inner.index.size(); i += 3 ) std::swap( inner.index[i + 1], inner.index[i + 2] );
                for ( int i = 0; i < inner.vcount(); ++i )
                {
                    const V3 n = inner.getNrm( i );
                    inner.setNrm( i, V3( -n.x, -n.y, -n.z ) );
                }
            }
            kit.add( "fittings", inner, OC( 0xe9e4d8, 0.25 ) );
            Geometry coffee = CircleGeometry( 0.039, 18 );
            coffee.applyMatrix4( mat4( mx, ytop + 0.082, mz, -PI / 2, 0, 0 ) );
            kit.add( "fittings", coffee, OC( 0x2a160b, 0.1 ) );
            Geometry base = CircleGeometry( 0.038, 18 );
            base.applyMatrix4( mat4( mx, ytop + 0.0005, mz, PI / 2, 0, 0 ) );
            kit.add( "fittings", base, OC( 0x1f4a3a, 0.4 ) );
            Geometry handle = torus( 0.026, 0.006, 6, 12, PI );
            handle.applyMatrix4( mat4( mx - 0.042, ytop + 0.048, mz, 0, 0, PI / 2 ) );
            kit.add( "fittings", handle, OC( 0x1f4a3a, 0.25 ) );
        }

        {
            const double top = y0 + 0.47;
            for ( int i = 0; i < 2; ++i )
            {
                const double dy = i * 0.05;
                Geometry v = roundedBox( 0.34, 0.05, 0.4, 0.02, 1 );
                v.applyMatrix4( mat4( 0.86, top + 0.025 + dy, 0.28 + i * 0.02, 0, 0.12 * i - 0.05, 0 ) );
                kit.add( "fittings", v, OC( 0xe2531a, 0.6, 0, 9 ) );
                for ( double dz : { -0.08, 0.08 } )
                {
                    Geometry st = box( 0.345, 0.052, 0.025 );
                    st.applyMatrix4( mat4( 0.86, top + 0.025 + dy, 0.28 + i * 0.02 + dz, 0, 0.12 * i - 0.05, 0 ) );
                    kit.add( "fittings", st, OC( 0x151515, 0.7 ) );
                }
            }
            Geometry chart = PlaneGeometry( 0.3, 0.22 );
            chart.applyMatrix4( mat4( 0.85, top + 0.002, 0.64, -PI / 2, 0, 0.3 ) );
            kit.add( "fittings", chart, OC( 0xffffff, 0.85, 0, 6 ) );
            for ( int k = 0; k < 5; ++k )
            {
                Geometry loop = torus( 0.15 - k * 0.004, 0.011, 6, 28 );
                loop.applyMatrix4( mat4( 0.62 + k * 0.004, y0 + 0.02 + k * 0.02, -0.14 + k * 0.006, PI / 2 + ( k % 2 ) * 0.06, 0, 0 ) );
                for ( int j = 0; j < loop.vcount(); ++j )
                {
                    loop.uv[(size_t)j * 2] = (float)( (double)loop.uv[(size_t)j * 2] * 0.94 );
                }
                kit.add( "fittings", loop, OC( 0x2c5a8c, 0.8, 0, 1 ) );
            }
        }
    }


    // ---------------------------------------------------------------- roof gear + animated part geometries
    inline void buildRoofGear( GeoKit& kit, HullLines& L, BoatParts& parts )
    {
        const HouseDef& H = house();
        const double yr = roofTopY( 0 );
        const double mz = -0.5;
        kit.add( "fittings", box( 0.18, 0.025, 0.18 ).translate( 0, yr + 0.005, mz ), optsWhitePaint() );
        kit.add( "fittings", rod( V3( 0, yr, mz ), V3( 0, 3.9, mz ), 0.042, 14, 0.03 ), optsWhitePaint() );
        const double ry = 3.02;
        Geometry arm = box( 0.1, 0.035, 0.34 );
        arm.translate( 0, ry - 0.02, mz + 0.19 );
        kit.add( "fittings", arm, optsWhitePaint() );
        Geometry plate = box( 0.34, 0.015, 0.34 );
        plate.translate( 0, ry, mz + 0.3 );
        kit.add( "fittings", plate, optsWhitePaint() );
        kit.add( "fittings", rod( V3( 0, ry - 0.02, mz + 0.04 ), V3( 0, ry - 0.2, mz + 0.01 ), 0.012, 6 ), optsWhitePaint() );
        Geometry radome = lathe( { V2( 0, 0 ), V2( 0.285, 0 ), V2( 0.3, 0.018 ), V2( 0.3, 0.095 ), V2( 0.29, 0.14 ),
                                   V2( 0.245, 0.188 ), V2( 0.16, 0.222 ), V2( 0.07, 0.234 ), V2( 0, 0.236 ) }, 24 );
        radome.translate( 0, ry + 0.008, mz + 0.3 );
        kit.add( "fittings", radome, OC( 0xf3f2ee, 0.4 ) );
        Geometry band = cylinder( 0.302, 0.302, 0.02, 24, 1, true );
        band.translate( 0, ry + 0.03, mz + 0.3 );
        kit.add( "fittings", band, OC( 0x3a3d42, 0.5 ) );

        const double sy = 3.45;
        Geometry spreader = box( 0.78, 0.03, 0.045 );
        spreader.translate( 0, sy - 0.05, mz );
        kit.add( "fittings", spreader, optsWhitePaint() );
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            const double hx = s * 0.4;
            Geometry housing = box( 0.055, 0.07, 0.11 );
            housing.translate( hx, sy, mz + 0.02 );
            kit.add( "fittings", housing, optsBlackPlastic() );
            Geometry lens = box( 0.014, 0.05, 0.085 );
            lens.translate( hx + s * 0.033, sy, mz + 0.03 );
            kit.add( "glow", lens, OC( s > 0 ? 0xff1a0e : 0x14ff5a, 0.2, 0, 0 ) );
            Geometry scr = box( 0.004, 0.07, 0.12 );
            scr.translate( hx - s * 0.03, sy, mz + 0.02 );
            kit.add( "fittings", scr, optsBlackPlastic() );
        }
        Geometry mhBase = cylinder( 0.036, 0.036, 0.03, 12 );
        mhBase.translate( 0, 3.915, mz );
        kit.add( "fittings", mhBase, optsBlackPlastic() );
        Geometry mhLens = cylinder( 0.03, 0.03, 0.065, 12 );
        mhLens.translate( 0, 3.962, mz );
        kit.add( "glow", mhLens, OC( 0xfff3dc, 0.2, 0, 0 ) );
        Geometry mhCap = cylinder( 0.034, 0.038, 0.016, 12 );
        mhCap.translate( 0, 4.003, mz );
        kit.add( "fittings", mhCap, optsBlackPlastic() );

        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            const double x = s * 1.02, z = -0.78, y = roofTopY( 1.02 );
            Geometry mount = roundedBox( 0.06, 0.07, 0.06, 0.01, 1 );
            mount.translate( x, y + 0.035, z );
            kit.add( "fittings", mount, optsStainless() );
            const double len = s > 0 ? 2.4 : 1.2;
            Geometry whip = cylinder( 0.005, 0.013, len, 8, 10 );
            whip.translate( x, y + 0.07 + len / 2, z );
            auxVertices( whip, [&]( const V3& p, int ) {
                return std::array<double,4>{ 0.3, 0, 3, dmax( 0.0, ( p.y - y - 0.07 ) / len ) };
            } );
            kit.add( "fittings", whip, OC( 0xf4f4f1 ) );
        }

        const double pz = 0.8;
        Geometry ped = roundedBox( 0.26, 0.28, 0.3, 0.03, 1 );
        ped.translate( 0, yr + 0.14, pz );
        kit.add( "fittings", ped, OC( 0xf3f2ee, 0.4 ) );
        parts.radarPivot = V3( 0, yr + 0.3, pz );

        const double sx = 0.42, szz = 1.05, syy = roofTopY( 0.42 );
        kit.add( "fittings", rod( V3( sx, syy, szz ), V3( sx, syy + 0.1, szz ), 0.03, 10 ), optsBlackPlastic() );
        Geometry head = cylinder( 0.065, 0.06, 0.15, 16 );
        head.applyMatrix4( mat4( sx, syy + 0.17, szz, PI / 2, 0, 0 ) );
        kit.add( "fittings", head, optsStainless() );
        Geometry sl = CircleGeometry( 0.058, 16 );
        sl.translate( sx, syy + 0.17, szz + 0.0755 );
        kit.add( "glow", sl, OC( 0xfff1d6, 0.2, 0, 4 ) );
        Geometry horn = lathe( { V2( 0.0, 0 ), V2( 0.018, 0.0 ), V2( 0.016, 0.1 ), V2( 0.024, 0.17 ), V2( 0.05, 0.22 ),
                                 V2( 0.046, 0.222 ), V2( 0.0, 0.2 ) }, 16 );
        horn.applyMatrix4( mat4( -sx, roofTopY( 0.42 ) + 0.07, szz - 0.12, PI / 2, 0, 0 ) );
        kit.add( "fittings", horn, optsStainless() );
        kit.add( "fittings", rod( V3( -sx, roofTopY( 0.42 ), szz ), V3( -sx, roofTopY( 0.42 ) + 0.07, szz ), 0.012, 6 ), optsStainless() );

        const double bx = 0.62, bz = -0.72;
        Geometry bracket = box( 0.12, 0.03, 0.12 );
        bracket.translate( bx, roofTopY( bx ) + 0.015, bz );
        kit.add( "fittings", bracket, optsStainless() );
        for ( GeoOpts& b : buoyGeometry() )
        {
            b.g.translate( bx, roofTopY( bx ) + 0.03, bz );
            kit.add( "fittings", b.g, b.opts );
        }

        for ( int si = 0; si < 2; ++si )
        {
            const double s = si == 0 ? 1.0 : -1.0;
            Geometry fl = roundedBox( 0.13, 0.07, 0.08, 0.01, 1 );
            fl.translate( s * 0.55, H.roofUnderY - 0.035, H.roofZ0 + 0.14 );
            kit.add( "fittings", fl, optsBlackPlastic() );
            Geometry lens2 = PlaneGeometry( 0.11, 0.06 );
            lens2.applyMatrix4( mat4( s * 0.55, H.roofUnderY - 0.071, H.roofZ0 + 0.14, PI / 2 + 0.35, 0, 0 ) );
            kit.add( "glow", lens2, OC( 0xfff1d6, 0.2, 0, 4 ) );
        }

        const double lx = wallX( L, -0.02, 1.72 ) + 0.05;
        Geometry ringG = torus( 0.235, 0.05, 8, 24 );
        ringG.applyMatrix4( mat4( lx, 1.72, -0.02, 0, PI / 2, 0 ) );
        // exact expression of the reference: |((a/(PI/2)) % 1 + 1) % 1 - 0.5| > 0.4 ? white : orange
        paintVertices( ringG, []( const V3& p, int ) -> uint32_t {
            const double a = std::atan2( p.y - 1.72, p.z + 0.02 );
            double m = std::fmod( a / ( PI / 2 ), 1.0 );
            m = std::fmod( m + 1.0, 1.0 );
            return std::fabs( m - 0.5 ) > 0.4 ? 0xf2f0ea : 0xf25a12;
        } );
        kit.add( "fittings", ringG, OR( 0.6 ) );
        Geometry hook = box( 0.03, 0.05, 0.08 );
        hook.translate( lx - 0.03, 1.72 + 0.26, -0.02 );
        kit.add( "fittings", hook, optsStainless() );
    }

    // Steering wheel: varnished mahogany destroyer wheel with a brass hub.
    // Local frame: +Z is the shaft axis (into the dash), spokes in the XY plane.
    inline Geometry wheelGeometry()
    {
        std::vector<Geometry> list;
        {
            Opts wood = OC( 0xe8b898, 0.3, 0 );
            const double R = 0.2;
            list.push_back( prepare( torus( R, 0.017, 8, 40 ), wood ) );
            for ( int i = 0; i < 6; ++i )
            {
                const double a = i * PI / 3 + PI / 6;
                const V3 dir( std::cos( a ), std::sin( a ), 0 );
                Geometry spoke = cylinder( 0.009, 0.013, R - 0.05, 8 );
                spoke.applyMatrix4( alignY( dir.clone().multiplyScalar( 0.05 + ( R - 0.05 ) / 2 ), dir ) );
                list.push_back( prepare( spoke, wood ) );
                Geometry handle = lathe( { V2( 0.0, 0 ), V2( 0.011, 0.0 ), V2( 0.013, 0.02 ), V2( 0.017, 0.045 ),
                                           V2( 0.012, 0.06 ), V2( 0.01, 0.07 ), V2( 0.015, 0.078 ), V2( 0.0, 0.086 ) }, 8 );
                handle.applyMatrix4( alignY( dir.clone().multiplyScalar( R - 0.005 ), dir ) );
                list.push_back( prepare( handle, wood ) );
            }
            Geometry hub = lathe( { V2( 0, -0.03 ), V2( 0.05, -0.03 ), V2( 0.058, -0.012 ), V2( 0.058, 0.012 ),
                                    V2( 0.05, 0.028 ), V2( 0.0, 0.03 ) }, 20 );
            { Mat4 r; r.makeRotationX( PI / 2 ); hub.applyMatrix4( r ); }
            list.push_back( prepare( hub, wood ) );
            Geometry cap = sphere( 0.032, 16, 6, 0, TAU, 0, PI / 2 );
            { Mat4 r; r.makeRotationX( -PI / 2 ); cap.applyMatrix4( r ); }
            cap.translate( 0, 0, -0.028 );
            list.push_back( prepare( cap, OC( 0xc8a050, 0.25, 1, 1 ) ) );
        }
        return mergePrepared( list );
    }
    // Throttle lever, local origin at the pivot, lever pointing +Y (neutral).
    inline Geometry throttleGeometry()
    {
        std::vector<Geometry> list;
        list.push_back( prepare( rod( V3( 0, -0.01, 0 ), V3( 0, 0.15, 0.015 ), 0.008, 8 ), optsStainless() ) );
        Geometry knob = sphere( 0.022, 14, 10 );
        knob.scale( 1, 1.15, 1 );
        knob.translate( 0, 0.165, 0.016 );
        list.push_back( prepare( knob, optsBlackPlastic() ) );
        Geometry boss = cylinder( 0.02, 0.02, 0.05, 12 );
        { Mat4 r; r.makeRotationZ( PI / 2 ); boss.applyMatrix4( r ); }
        list.push_back( prepare( boss, optsStainless() ) );
        return mergePrepared( list );
    }
    // Open-array radar antenna, local origin on the rotation axis at the pedestal top.
    inline Geometry radarArrayGeometry()
    {
        std::vector<Geometry> list;
        list.push_back( prepare( cylinder( 0.05, 0.06, 0.06, 14 ), OC( 0xf3f2ee, 0.4 ) ) );
        Geometry bar = roundedBox( 1.05, 0.12, 0.1, 0.035, 2 );
        bar.translate( 0, 0.09, 0 );
        list.push_back( prepare( bar, OC( 0xf3f2ee, 0.4 ) ) );
        Geometry stripe = box( 0.95, 0.028, 0.004 );
        stripe.translate( 0, 0.09, 0.051 );
        list.push_back( prepare( stripe, OC( 0x2c2f35, 0.5 ) ) );
        return mergePrepared( list );
    }

    inline void buildWheelhouse( GeoKit& kit, HullLines& L, BoatParts& parts )
    {
        buildWalls( kit, L );
        buildWindshield( kit, L );
        buildRoof( kit, L );
        buildConsole( kit, L, parts );
        buildSeating( kit, L );
        buildCabinDetail( kit, L );
        buildRoofGear( kit, L, parts );
    }


    // ---------------------------------------------------------------- Running gear (propeller + rudder)
    struct PropDef { V3 position = V3( 0, -0.53, -3.3 ); double radius = 0.21, blades = 4, pitch = 0.42; };
    inline const PropDef& propDef() { static PropDef p; return p; }
    struct RudderDef
    {
        V3 pivot = V3( 0, -0.52, -3.58 );
        double top = -0.33, bottom = -0.72, lead = 0.08, trail = -0.27, maxAngle = 0.61;
    };
    inline const RudderDef& rudderDef() { static RudderDef r; return r; }
    inline Opts optsBronze() { return OC( 0xc8905a, 0.3, 1 ); }

    // Four-blade right-handed propeller. Local frame: shaft axis +Z (forward).
    inline Geometry propellerGeometry()
    {
        const PropDef& PROP = propDef();
        const double R = PROP.radius;
        const int blades = (int)PROP.blades;
        const double P = PROP.pitch;
        std::vector<Geometry> list;
        Geometry hub = lathe( { V2( 0, -0.09 ), V2( 0.015, -0.085 ), V2( 0.03, -0.068 ), V2( 0.043, -0.04 ), V2( 0.048, 0.0 ),
                                V2( 0.047, 0.04 ), V2( 0.042, 0.06 ), V2( 0, 0.06 ) }, 18 );
        { Mat4 r; r.makeRotationX( PI / 2 ); hub.applyMatrix4( r ); }
        list.push_back( prepare( hub, optsBronze() ) );

        const double rh = 0.042;
        const int NR = 9, NC = 9;
        for ( int b = 0; b < blades; ++b )
        {
            const double theta0 = b * PI * 2 / blades;
            std::vector<std::vector<V3>> mid;
            for ( int i = 0; i < NR; ++i )
            {
                const double rho = (double)i / ( NR - 1 );
                const double r = rh + ( R - rh ) * rho;
                const double chord = 0.15 * std::sqrt( dmax( 0.0, 1.0 - std::pow( rho, 2.4 ) ) )
                                   * ( 0.62 + 0.38 * std::sin( PI * dmin( 1.0, rho * 1.4 ) ) ) + 0.002;
                const double phi = std::atan2( P, 2 * PI * r );
                const double skew = 0.32 * rho * rho;
                std::vector<V3> row;
                for ( int k = 0; k < NC; ++k )
                {
                    const double c = -1 + 2.0 * k / ( NC - 1 );
                    const double s = c * chord * 0.5;
                    const double th = theta0 - skew + s * std::cos( phi ) / r;
                    row.push_back( V3( std::cos( th ) * r, std::sin( th ) * r, s * std::sin( phi ) ) );
                }
                mid.push_back( row );
            }
            std::vector<std::vector<V3>> face, back;
            for ( int i = 0; i < NR; ++i )
            {
                const double rho = (double)i / ( NR - 1 );
                std::vector<V3> fr, br;
                for ( int k = 0; k < NC; ++k )
                {
                    const double c = -1 + 2.0 * k / ( NC - 1 );
                    V3 du = mid[(size_t)dmin( NR - 1, i + 1 )][(size_t)k].clone().sub( mid[(size_t)dmax( 0, i - 1 )][(size_t)k] );
                    V3 dv = mid[(size_t)i][(size_t)dmin( NC - 1, k + 1 )].clone().sub( mid[(size_t)i][(size_t)dmax( 0, k - 1 )] );
                    V3 n = du.clone().cross( dv ).normalize();
                    const double t = 0.013 * ( 1 - 0.8 * rho ) * std::sqrt( dmax( 0.0, 1 - c * c ) ) * ( 1 - std::pow( rho, 8 ) );
                    fr.push_back( mid[(size_t)i][(size_t)k].clone().addScaledVector( n, t * 0.5 ) );
                    br.push_back( mid[(size_t)i][(size_t)k].clone().addScaledVector( n, -t * 0.5 ) );
                }
                face.push_back( fr ); back.push_back( br );
            }
            Geometry gf = gridSurface( face );
            Geometry gb = gridSurface( back, true );
            V3 probe = face[4][4].clone().sub( back[4][4] );
            orientTowards( gf, probe );
            orientTowards( gb, probe.clone().negate() );
            gf.computeVertexNormals();
            gb.computeVertexNormals();
            list.push_back( prepare( gf, optsBronze() ) );
            list.push_back( prepare( gb, optsBronze() ) );
        }
        return mergePrepared( list );
    }

    // Balanced spade rudder on a stock; local origin on the stock axis at mid blade.
    inline Geometry rudderGeometry()
    {
        const RudderDef& RUD = rudderDef();
        const double yTop = RUD.top - RUD.pivot.y, yBot = RUD.bottom - RUD.pivot.y;
        auto foil = [&]( double chordScale, double y ) {
            const double c = ( RUD.lead - RUD.trail ) * chordScale;
            const double z0 = RUD.lead * chordScale;
            const int N = 12;
            std::vector<V2> pts;
            for ( int i = 0; i <= N; ++i )
            {
                const double x = 1 - std::cos( PI * i / N ) * 0.5 - 0.5;
                const double yt = 5 * 0.14 * ( 0.2969 * std::sqrt( x ) - 0.126 * x - 0.3516 * x * x
                                             + 0.2843 * std::pow( x, 3.0 ) - 0.1036 * std::pow( x, 4.0 ) );
                pts.push_back( V2( z0 - x * c, yt * c ) );
            }
            std::vector<V3> loop;
            for ( int i = 0; i <= N; ++i ) loop.push_back( V3( pts[(size_t)i].y, y, pts[(size_t)i].x ) );
            for ( int i = N - 1; i >= 1; --i ) loop.push_back( V3( -pts[(size_t)i].y, y, pts[(size_t)i].x ) );
            return loop;
        };
        std::vector<V3> bottomLoop = foil( 0.92, yBot ), topLoop = foil( 1.0, yTop );
        std::vector<std::vector<V3>> rows;
        std::vector<V3> b2 = bottomLoop; b2.push_back( bottomLoop[0].clone() );
        std::vector<V3> t2 = topLoop; t2.push_back( topLoop[0].clone() );
        rows.push_back( b2 ); rows.push_back( t2 );
        Geometry side = gridSurface( rows );
        double dot = 0;
        for ( int i = 0; i < side.vcount(); ++i )
        {
            const V3 a = side.getPos( i ), b = side.getNrm( i );
            dot += b.x * a.x;
        }
        if ( dot < 0 )
        {
            std::vector<uint32_t> idx = side.index;
            for ( size_t i = 0; i < idx.size(); i += 3 ) std::swap( idx[i + 1], idx[i + 2] );
            side.setIndex( idx );
            side.computeVertexNormals();
        }
        const Opts opts = OC( palette().antifouling, 0.75 );
        std::vector<Geometry> list;
        list.push_back( prepare( side, opts ) );
        list.push_back( prepare( fanCap( bottomLoop, V3( 0, -1, 0 ) ), opts ) );
        list.push_back( prepare( fanCap( topLoop, V3( 0, 1, 0 ) ), opts ) );
        Geometry stock = cylinder( 0.022, 0.022, 0.3, 10 );
        stock.translate( 0, yTop + 0.15, 0 );
        list.push_back( prepare( stock, optsBronze() ) );
        Geometry heel = cylinder( 0.012, 0.012, 0.05, 8 );
        heel.translate( 0, yBot - 0.015, 0 );
        list.push_back( prepare( heel, optsBronze() ) );
        return mergePrepared( list );
    }

    // ---------------------------------------------------------------- half-float (DataUtils, truncating)
    inline uint16_t toHalfFloat( double val )
    {
        if ( std::fabs( val ) > 65504 ) val = val < 0 ? -65504 : 65504;
        val = dmax( -65504.0, dmin( 65504.0, val ) );
        const float f = (float)val;
        uint32_t x; std::memcpy( &x, &f, 4 );
        const uint32_t sign = ( x >> 16 ) & 0x8000u;
        const uint32_t exp = ( x >> 23 ) & 0xffu;
        const uint32_t mant = x & 0x7fffffu;
        if ( exp == 0xff ) return (uint16_t)( sign | 0x7c00u | ( mant >> 13 ) );
        const int e = (int)exp - 127 + 15;
        if ( e >= 0x1f ) return (uint16_t)( sign | 0x7c00u );
        if ( e <= 0 ) return (uint16_t)( e < -10 ? sign : sign | ( ( mant | 0x800000u ) >> ( 14 - e ) ) );
        return (uint16_t)( sign | ( (uint32_t)e << 10 ) | ( mant >> 13 ) );
    }
    inline double fromHalfFloat( uint16_t h )
    {
        const double sign = ( h & 0x8000 ) ? -1.0 : 1.0;
        const int e = ( h >> 10 ) & 0x1f;
        const int m = h & 0x3ff;
        if ( e == 0 ) return sign * std::ldexp( 1.0, -14 ) * ( m / 1024.0 );
        if ( e == 0x1f ) return m ? std::numeric_limits<double>::quiet_NaN() : sign * std::numeric_limits<double>::infinity();
        return sign * std::ldexp( 1.0, e - 15 ) * ( 1 + m / 1024.0 );
    }

    // Number.prototype.toFixed(4) semantics: correctly rounded decimal, ties away from zero
    // (printf %.4f rounds ties to even, which differs for e.g. 0.28125).
    inline std::string f4( double v )
    {
        if ( v == 0.0 ) v = 0.0;
        const bool neg = v < 0.0;
        const double av = std::fabs( v );
        const long long n4 = (long long)std::llround( av * 10000.0 );
        std::string s;
        if ( neg ) s += "-";
        s += std::to_string( n4 / 10000 );
        s += ".";
        char buf[16];
        std::snprintf( buf, sizeof( buf ), "%04lld", (long long)( n4 % 10000 ) );
        s += buf;
        return s;
    }

    struct MeshOut
    {
        std::string name;
        Geometry geo;
        int nv = 0, ni = 0;
        V3 pivotRef, axisRef, pivot, axis;
        uint32_t animated = 0;
        uint32_t voff = 0, ioff = 0;
    };


    // ---------------------------------------------------------------- assembly
    inline void wrU32( std::vector<unsigned char>& b, size_t off, uint32_t v ) { std::memcpy( &b[off], &v, 4 ); }
    inline void wrF32( std::vector<unsigned char>& b, size_t off, float v ) { std::memcpy( &b[off], &v, 4 ); }

    inline BoatResult build()
    {
        const Palette& PAL = palette();
        (void)PAL;
        HullLines lines;
        GeoKit kit;
        BoatParts parts;
        buildHull( kit, lines );
        buildWheelhouse( kit, lines, parts );
        buildDeckGear( kit, lines, parts.flagPivot );

        Mat4 M; M.set( -1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1 );
        const V3 ONE( 1, 1, 1 );
        auto mapP = []( const V3& p ) { return V3( -p.x, p.z, p.y ); };
        auto mapA = []( const V3& a ) { return V3( -a.x, a.z, a.y ); };

        std::vector<MeshOut> meshes;
        auto addMesh = [&]( const std::string& name, const Geometry& geoIn, const V3& pivotRef, const V3& axisRef, uint32_t animated ) {
            MeshOut m;
            m.name = name;
            m.geo = geoIn;
            m.geo.applyMatrix4( M );
            m.nv = m.geo.vcount();
            m.ni = m.geo.icount();
            m.pivotRef = pivotRef;
            m.axisRef = axisRef;
            m.animated = animated;
            meshes.push_back( m );
        };

        const char* STATIC_BUCKETS[7] = { "hull", "gelcoat", "wood", "fittings", "trap", "glow", "glass" };
        for ( int i = 0; i < 7; ++i )
        {
            Geometry g;
            if ( ! kit.merged( STATIC_BUCKETS[i], g ) ) throw std::runtime_error( std::string( "empty bucket " ) + STATIC_BUCKETS[i] );
            addMesh( std::string( "boat-" ) + STATIC_BUCKETS[i], g, V3( 0, 0, 0 ), V3( 0, 0, 1 ), 0 );
        }
        {
            Quat q; q.setFromUnitVectors( V3( 0, 0, 1 ), parts.wheelAxis.clone() );
            Mat4 wm; wm.compose( parts.wheelCenter, q, ONE );
            Geometry wg = wheelGeometry();
            wg.applyMatrix4( wm );
            addMesh( "boat-wheel", wg, parts.wheelCenter, parts.wheelAxis, 1 );
        }
        {
            Geometry g = throttleGeometry();
            g.translate( parts.throttlePivot.x, parts.throttlePivot.y, parts.throttlePivot.z );
            addMesh( "boat-throttle", g, parts.throttlePivot, V3( 1, 0, 0 ), 1 );
        }
        {
            Geometry g = radarArrayGeometry();
            g.translate( parts.radarPivot.x, parts.radarPivot.y, parts.radarPivot.z );
            addMesh( "boat-radar", g, parts.radarPivot, V3( 0, 1, 0 ), 1 );
        }
        {
            Geometry g = propellerGeometry();
            const V3 P = propDef().position;
            g.translate( P.x, P.y, P.z );
            addMesh( "boat-propeller", g, P, V3( 0, 0, 1 ), 1 );
        }
        {
            Geometry g = rudderGeometry();
            const V3 P = rudderDef().pivot;
            g.translate( P.x, P.y, P.z );
            addMesh( "boat-rudder", g, P, V3( 0, 1, 0 ), 1 );
        }

        long totalV = 0, totalI = 0;
        for ( MeshOut& m : meshes )
        {
            m.pivot = mapP( m.pivotRef );
            m.axis = mapA( m.axisRef );
            totalV += m.nv;
            totalI += m.ni;
        }

        BoatResult R;
        R.meshes = (int)meshes.size();
        R.vertices = totalV;
        R.triangles = totalI / 3;

        // ---- TWB1
        const size_t HEADER = 8, REC = 72;
        size_t off = HEADER + REC * meshes.size();
        for ( MeshOut& m : meshes ) { m.voff = (uint32_t)off; off += (size_t)m.nv * 15 * 4; }
        for ( MeshOut& m : meshes ) { m.ioff = (uint32_t)off; off += (size_t)m.ni * 4; }
        R.bin.assign( off, 0 );
        std::memcpy( &R.bin[0], "TWB1", 4 );
        wrU32( R.bin, 4, (uint32_t)meshes.size() );
        for ( size_t i = 0; i < meshes.size(); ++i )
        {
            const MeshOut& m = meshes[i];
            const size_t r = HEADER + i * REC;
            std::memcpy( &R.bin[r], m.name.c_str(), std::min<size_t>( m.name.size(), 23 ) );
            wrU32( R.bin, r + 24, (uint32_t)m.nv );
            wrU32( R.bin, r + 28, (uint32_t)m.ni );
            wrF32( R.bin, r + 32, (float)m.pivot.x ); wrF32( R.bin, r + 36, (float)m.pivot.y ); wrF32( R.bin, r + 40, (float)m.pivot.z );
            wrF32( R.bin, r + 44, (float)m.axis.x ); wrF32( R.bin, r + 48, (float)m.axis.y ); wrF32( R.bin, r + 52, (float)m.axis.z );
            wrU32( R.bin, r + 56, m.animated );
            wrU32( R.bin, r + 60, m.voff );
            wrU32( R.bin, r + 64, m.ioff );
        }
        for ( const MeshOut& m : meshes )
        {
            for ( int k = 0; k < m.nv; ++k )
            {
                const size_t b = (size_t)m.voff + (size_t)k * 60;
                const Geometry& g = m.geo;
                const float v[15] = {
                    g.pos[(size_t)k*3], g.pos[(size_t)k*3+1], g.pos[(size_t)k*3+2],
                    g.nrm[(size_t)k*3], g.nrm[(size_t)k*3+1], g.nrm[(size_t)k*3+2],
                    g.uv[(size_t)k*2], g.uv[(size_t)k*2+1],
                    g.col[(size_t)k*3], g.col[(size_t)k*3+1], g.col[(size_t)k*3+2],
                    g.aux[(size_t)k*4], g.aux[(size_t)k*4+1], g.aux[(size_t)k*4+2], g.aux[(size_t)k*4+3]
                };
                std::memcpy( &R.bin[b], v, 60 );
            }
            for ( int k = 0; k < m.ni; ++k ) wrU32( R.bin, (size_t)m.ioff + (size_t)k * 4, m.geo.index[(size_t)k] );
        }

        // ---- twboat_hull.txt: WakeSim._bakeHull, values stored as f16
        {
            const int NX = 24, NZ = 112;
            const double X1 = 1.9, Z0 = lines.zAft - 0.8, Z1 = lines.wlEnd + 0.8, RG = 0.55;
            std::vector<double> vals;
            vals.reserve( (size_t)NX * NZ );
            for ( int iz = 0; iz < NZ; ++iz )
                for ( int ix = 0; ix < NX; ++ix )
                {
                    const double x = ( ix + 0.5 ) / NX * X1, z = Z0 + ( iz + 0.5 ) / NZ * ( Z1 - Z0 );
                    double sum = 0, wsum = 0;
                    for ( int u = -3; u <= 3; ++u )
                        for ( int v = -3; v <= 3; ++v )
                        {
                            const double dx = u / 3.0 * RG, dz = v / 3.0 * RG;
                            const double wgt = std::exp( - ( dx * dx + dz * dz ) / ( RG * RG * 0.4 ) );
                            const double y = lines.bottomAt( x + dx, z + dz );
                            sum += wgt * ( std::isfinite( y ) ? dmax( 0.0, -y ) : 0.0 );
                            wsum += wgt;
                        }
                    const bool edge = ix == NX - 1 || iz == 0 || iz == NZ - 1;
                    const double val = edge ? 0.0 : sum / wsum;
                    vals.push_back( fromHalfFloat( toHalfFloat( val ) ) );
                }
            std::string t = "24 112 " + f4( X1 ) + " " + f4( Z0 ) + " " + f4( Z1 ) + "\n";
            for ( int iz = 0; iz < NZ; ++iz )
            {
                for ( int ix = 0; ix < NX; ++ix )
                {
                    if ( ix ) t += " ";
                    t += f4( vals[(size_t)iz * NX + ix] );
                }
                t += "\n";
            }
            R.hullText = t;
        }

        // ---- twboat_samples.txt: effective waterplane samples (BoatController)
        std::vector<HullSample> eff;
        const V3 cb = lines.centerOfBuoyancy;
        const double cbz = cb.z;
        {
            const std::vector<HullSample> raw = lines.buildHullSamples( 8 );
            eff.reserve( raw.size() );
            for ( const HullSample& s : raw )
                eff.push_back( HullSample{ V3( s.position.x * 0.79, s.position.y, cbz + ( s.position.z - cbz ) * 0.9 ), s.area, s.depth, s.bottomY } );
        }
        double pitchK = 0;
        for ( const HullSample& s : eff ) pitchK += s.area * std::pow( s.position.z - cbz, 2.0 );
        const double pitchStiffness = 1025.0 * 9.81 * pitchK;
        {
            std::string t;
            for ( const HullSample& s : eff )
                t += f4( s.position.x ) + " " + f4( s.position.y ) + " " + f4( s.position.z ) + " "
                   + f4( s.area ) + " " + f4( s.bottomY ) + "\n";
            R.samplesText = t;
        }

        // ---- twboat_hydro.txt: BoatModel hydrostatics + BoatController constants
        double maxBeam = 0;
        for ( int i = 0; i <= 200; ++i ) maxBeam = dmax( maxBeam, lines.sheerX( i / 200.0 ) );
        const double beam = maxBeam * 2;
        const double mass = jsRound( 1025.0 * lines.canoeVolume );
        const double kRoll = 0.36 * beam, kPitch = 0.26 * lines.length, kYaw = 0.27 * lines.length;
        const double inertia[3] = { mass * kPitch * kPitch, mass * kYaw * kYaw, mass * kRoll * kRoll * 1.24 };
        {
            std::string t;
            t += "mass " + f4( mass ) + "\n";
            t += "com " + f4( 0.0 ) + " " + f4( 0.3 ) + " " + f4( cbz ) + "\n";
            t += "inertia " + f4( inertia[0] ) + " " + f4( inertia[1] ) + " " + f4( inertia[2] ) + "\n";
            t += "pitchStiffness " + f4( pitchStiffness ) + "\n";
            const double STATIONS[7][2] = { { -3.4, 0.73 }, { -2.3, 0.78 }, { -1.2, 0.8 }, { -0.1, 0.77 }, { 1.0, 0.62 }, { 2.1, 0.33 }, { 3.2, 0.14 } };
            for ( int i = 0; i < 7; ++i ) t += "station " + std::to_string( i ) + " " + f4( STATIONS[i][0] ) + " " + f4( STATIONS[i][1] ) + "\n";
            R.hydroText = t;
        }

        // ---- twboat_spray.txt: BoatSpray contacts + collision outline
        {
            const int SEGMENTS = 3;
            const double zStem = lines.wlEnd - 0.02;
            double maxHB = 0;
            for ( double z = lines.wlStart; z <= lines.wlEnd; z += 0.05 ) maxHB = dmax( maxHB, lines.halfBeamAt( z ) );
            double zSh = zStem;
            while ( zSh > lines.wlStart && lines.halfBeamAt( zSh ) < 0.92 * maxHB ) zSh -= 0.05;
            struct Contact { double side; V3 a, b, n; double len; };
            std::vector<Contact> contacts;
            for ( int si = 0; si < 2; ++si )
            {
                const double s = si == 0 ? 1.0 : -1.0;
                std::vector<V3> pts;
                for ( int i = 0; i <= SEGMENTS; ++i )
                {
                    const double f = std::pow( (double)i / SEGMENTS, 1.3 );
                    const double z = zStem + ( zSh - zStem ) * f;
                    pts.push_back( V3( s * ( lines.halfBeamAt( z ) + 0.03 ), 0.05, z ) );
                }
                for ( int i = 0; i < SEGMENTS; ++i )
                {
                    const V3& a = pts[(size_t)i]; const V3& b = pts[(size_t)i + 1];
                    V3 t3( b.x - a.x, 0, b.z - a.z );
                    t3.normalize();
                    Contact c;
                    c.side = s; c.a = a; c.b = b; c.n = V3( -s * t3.z, 0, s * t3.x );
                    c.len = a.distanceTo( b );
                    contacts.push_back( c );
                }
            }
            double hbTop = 0;
            for ( int i = 0; i <= 200; ++i ) hbTop = dmax( hbTop, lines.sheerX( i / 200.0 ) );
            double zShTop = lines.zBow;
            while ( zShTop > lines.zAft && lines.sheerX( lines.tAtSheerZ( zShTop ) ) < 0.95 * hbTop ) zShTop -= 0.05;
            double zShWL = zStem;
            while ( zShWL > lines.wlStart && lines.halfBeamAt( zShWL ) < 0.95 * maxHB ) zShWL -= 0.05;
            double bmin[3] = { 1e30, 1e30, 1e30 }, bmax[3] = { -1e30, -1e30, -1e30 };
            auto addBox = [&]( const V3& mn, const V3& mx ) {
                bmin[0] = dmin( bmin[0], mn.x ); bmin[1] = dmin( bmin[1], mn.y ); bmin[2] = dmin( bmin[2], mn.z );
                bmax[0] = dmax( bmax[0], mx.x ); bmax[1] = dmax( bmax[1], mx.y ); bmax[2] = dmax( bmax[2], mx.z );
            };
            {
                const double x0 = houseHalfWidth( lines, lines.houseBack ) - house().wallT;
                const double x1 = houseHalfWidth( lines, lines.houseBack );
                const double y0 = lines.sheerY( lines.tAtSheerZ( lines.houseBack ) ), y1 = house().roofUnderY;
                for ( int si = 0; si < 2; ++si )
                {
                    const double s = si == 0 ? 1.0 : -1.0;
                    addBox( V3( dmin( s * x0, s * x1 ), y0, lines.houseBack ), V3( dmax( s * x0, s * x1 ), y1, lines.houseFront ) );
                }
                addBox( V3( -1.25, house().roofUnderY, house().roofZ0 ), V3( 1.25, roofTopY( 0 ), house().roofZ1 ) );
            }
            const double shape[10] = {
                lines.zAft, zShTop, lines.zBow, hbTop + 0.02,
                zShWL, lines.wlEnd, maxHB + 0.01,
                lines.sheerY( 0 ) + 0.04, lines.sheerY( 1 ) + 0.04, -0.8
            };
            const char* SHAPE_KEYS[10] = { "zAft", "zShoulder", "zStem", "halfBeam", "wlShoulder", "wlStem", "wlHalfBeam", "ySheerAft", "ySheerStem", "yBottom" };
            std::string t;
            for ( const Contact& c : contacts )
            {
                t += "C " + ( c.side > 0 ? std::string( "1" ) : std::string( "-1" ) ) + " ";
                t += f4( c.a.x ) + " " + f4( c.a.y ) + " " + f4( c.a.z ) + " ";
                t += f4( c.b.x ) + " " + f4( c.b.y ) + " " + f4( c.b.z ) + " ";
                t += f4( c.n.x ) + " " + f4( c.n.y ) + " " + f4( c.n.z ) + " " + f4( c.len ) + "\n";
            }
            for ( int i = 0; i < 10; ++i ) t += "S " + std::string( SHAPE_KEYS[i] ) + " " + f4( shape[i] ) + "\n";
            t += "B " + f4( bmin[0] ) + " " + f4( bmin[1] ) + " " + f4( bmin[2] ) + " "
               + f4( bmax[0] ) + " " + f4( bmax[1] ) + " " + f4( bmax[2] ) + "\n";
            R.sprayText = t;
        }
        return R;
    }

} // namespace boat

inline BoatResult generateBoat( int seed = 7 )
{
    (void)seed; // the reference boat is fully deterministic (no RNG anywhere in its builders)
    return boat::build();
}
} // namespace twGen

#endif // TW_GEN_BOAT_H
