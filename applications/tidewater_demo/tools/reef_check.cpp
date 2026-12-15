// reef_check.cpp -- generates the reef with the C++ runtime generator and compares it against
// the headless reference bake (reference/tools_gen_reef.mjs -> build/ref/reef_ref.bin).
//
//   reef_check.exe             generate (7 s seed), write build/gen_assets/reef/twreef.bin and
//                              compare against build/ref/reef_ref.bin + .txt
//   reef_check.exe --no-dump   same, without writing the asset
//   reef_check.exe <ref.bin> <ref.txt> <dump.bin>
//
// Exit code 0 = all checks pass, non-zero = a structural / numeric mismatch (the report says which).
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")

#include "../gen/tw_gen_reef.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
struct RefBake
{
    bool ok = false;
    unsigned int nChunk = 0, nv = 0;
    std::vector<unsigned char> bytes;
    const float* vf = nullptr;
    const unsigned int* idx = nullptr;
    size_t ni = 0;
    const unsigned char* chunkTable = nullptr;
};

RefBake loadRef( const char* path )
{
    RefBake r;
    FILE* fp = std::fopen( path, "rb" );
    if ( !fp ) { std::printf( "[reef_check] cannot open reference bake %s\n", path ); return r; }
    std::fseek( fp, 0, SEEK_END );
    const long size = std::ftell( fp );
    std::fseek( fp, 0, SEEK_SET );
    r.bytes.resize( (size_t)size );
    if ( std::fread( r.bytes.data(), 1, r.bytes.size(), fp ) != r.bytes.size() ) { std::fclose( fp ); return r; }
    std::fclose( fp );
    if ( r.bytes.size() < 16 || std::memcmp( r.bytes.data(), "TWREEF01", 8 ) != 0 ) return r;
    std::memcpy( &r.nChunk, r.bytes.data() + 8, 4 );
    std::memcpy( &r.nv, r.bytes.data() + 12, 4 );
    const size_t chunkBytes = 16 + (size_t)r.nChunk * 32;
    const size_t vBytes = (size_t)r.nv * 13 * 4;
    if ( chunkBytes + vBytes > r.bytes.size() ) return r;
    r.chunkTable = r.bytes.data() + 16;
    r.vf = (const float*)( r.bytes.data() + chunkBytes );
    r.idx = (const unsigned int*)( r.bytes.data() + chunkBytes + vBytes );
    r.ni = ( r.bytes.size() - chunkBytes - vBytes ) / 4;
    r.ok = true;
    return r;
}

int readStats( const char* path, long& instances, long& baked, long& chunks, long& verts, long& tris,
               std::vector<std::array<double, 9>>& kinds )
{
    FILE* fp = std::fopen( path, "r" );
    if ( !fp ) { std::printf( "[reef_check] cannot open %s\n", path ); return 0; }
    char line[1024];
    int kindRows = 0;
    while ( std::fgets( line, sizeof( line ), fp ) )
    {
        if ( std::strncmp( line, "kind ", 5 ) == 0 )
        {
            std::array<double, 9> k{};
            if ( std::sscanf( line + 5, "%lf %lf %lf %lf %lf %lf %lf %lf %lf",
                 &k[0], &k[1], &k[2], &k[3], &k[4], &k[5], &k[6], &k[7], &k[8] ) == 9 )
            {
                kinds.push_back( k ); kindRows ++;
            }
            continue;
        }
        long v = 0;
        if ( std::sscanf( line, "instances_total %ld", &v ) == 1 ) { instances = v; continue; }
        if ( std::sscanf( line, "instances_baked %ld", &v ) == 1 ) { baked = v; continue; }
        if ( std::sscanf( line, "chunks %ld", &v ) == 1 ) { chunks = v; continue; }
        if ( std::sscanf( line, "vertices %ld", &v ) == 1 ) { verts = v; continue; }
        if ( std::sscanf( line, "triangles %ld", &v ) == 1 ) { tris = v; continue; }
    }
    std::fclose( fp );
    return kindRows;
}

bool finiteF( float f ) { return std::isfinite( (double)f ); }

std::vector<std::pair<std::string, long>> readTypes( const char* path )
{
    std::vector<std::pair<std::string, long>> out;
    FILE* fp = std::fopen( path, "r" );
    if ( !fp ) return out;
    char line[1024], name[128];
    long n = 0;
    while ( std::fgets( line, sizeof( line ), fp ) )
        if ( std::sscanf( line, "type %127s %ld", name, &n ) == 2 ) out.push_back( { name, n } );
    std::fclose( fp );
    return out;
}
}

int main( int argc, char** argv )
{
    const char* refPath = "build/ref/reef_ref.bin";
    const char* statsPath = "build/ref/reef_ref_stats.txt";
    const char* dumpPath = "build/gen_assets/reef/twreef.bin";
    if ( argc >= 4 ) { refPath = argv[ 1 ]; statsPath = argv[ 2 ]; dumpPath = argv[ 3 ]; }
    else if ( argc >= 2 && std::strcmp( argv[ 1 ], "--no-dump" ) == 0 ) dumpPath = 0;

    std::printf( "[reef_check] reference %s\n", refPath );
    RefBake ref = loadRef( refPath );
    std::printf( "[reef_check] reference: %u chunks, %u vertices, %llu triangles, %.2f MB%s\n",
                 ref.nChunk, ref.nv, (unsigned long long)( ref.ni / 3 ), ref.bytes.size() / 1048576.0,
                 ref.ok ? "" : " (INVALID)" );

    const ULONGLONG t0 = GetTickCount64();
    // M2: the oracle comparison is against the original review-camera-only bake (extended = false);
    // the runtime default (extended = true) adds the bay-foreground layer and is checked separately
    // at the end of this file.
    twGen::ReefResult res = twGen::generateReef( 7, 0, false );
    const double genSeconds = ( GetTickCount64() - t0 ) / 1000.0;
    PROCESS_MEMORY_COUNTERS pmc;
    std::memset( &pmc, 0, sizeof( pmc ) );
    GetProcessMemoryInfo( GetCurrentProcess(), &pmc, sizeof( pmc ) );

    std::printf( "[reef_check] C++      : %d chunks, %ld vertices, %ld triangles, %.2f MB in %.2f s (peak %.0f MB)\n",
                 res.chunks, res.vertices, res.triangles, res.twreef.size() / 1048576.0, genSeconds,
                 pmc.PeakWorkingSetSize / 1048576.0 );
    std::printf( "[reef_check] instances: %ld placed (%ld baked by the review camera)\n",
                 res.instances, res.instancesBaked );

    int failures = 0;
    const auto fail = [&]( const char* what ) { std::printf( "  FAIL %s\n", what ); failures ++; };

    // ---- fish floor grid (fish.inc TWHF01: twFishLoad / twFishFloor) ------------------------
    {
        const unsigned char* d = res.hf.data();
        float hx0 = 0, hz0 = 0, cell = 0;
        unsigned int W = 0, H = 0;
        if ( res.hf.size() >= 32 && std::memcmp( d, "TWHF01", 6 ) == 0 )
        {
            std::memcpy( &hx0, d + 8, 4 ); std::memcpy( &hz0, d + 12, 4 );
            std::memcpy( &W, d + 16, 4 ); std::memcpy( &H, d + 20, 4 );
            std::memcpy( &cell, d + 24, 4 );
        }
        const size_t expectBytes = 32 + (size_t)W * H * 4;
        std::printf( "[reef_check] hf       : TWHF01 %ux%u cell %.2f m, %zu bytes (%.2f MB), grid x [%.1f .. %.1f] z [%.1f .. %.1f]\n",
                     W, H, cell, res.hf.size(), res.hf.size() / 1048576.0,
                     hx0, hx0 + ( W > 0 ? ( W - 1 ) * cell : 0 ), hz0, hz0 + ( H > 0 ? ( H - 1 ) * cell : 0 ) );
        if ( res.hf.size() < 32 || std::memcmp( d, "TWHF01", 6 ) != 0 ) fail( "hf: bad TWHF01 magic" );
        else if ( res.hf.size() != expectBytes ) fail( "hf: byte size does not match 32 + W*H*4" );
        else if ( (int)W != res.hfW || (int)H != res.hfH || hx0 != res.hfX0 || hz0 != res.hfZ0 || cell != res.hfCell )
            fail( "hf: header fields disagree with the generator's own record" );
        else
        {
            const float* h = (const float*)( d + 32 );
            long filled = 0; float hmax = -1e30f;
            for ( size_t k = 0; k < (size_t)W * H; k ++ )
                if ( h[ k ] > -999.0f ) { filled ++; if ( h[ k ] > hmax ) hmax = h[ k ]; }
            std::printf( "[reef_check] hf stats : %ld of %u cells carry reef framework (%.1f%%), max height %.2f m, %.2f ms\n",
                         filled, W * H, 100.0 * filled / (double)( (size_t)W * H ), hmax, res.hfMs );

            // the reef bake's own extent, mapped back to the reference frame (ref x = -local x, z = local y)
            const unsigned int* chunkTable = (const unsigned int*)( res.twreef.data() + 16 );
            const float* cv = (const float*)( res.twreef.data() + 16 + (size_t)res.chunks * 32 );
            float rminx = 1e30f, rminz = 1e30f, rmaxx = -1e30f, rmaxz = -1e30f;
            for ( long i = 0; i < res.vertices; i ++ )
            {
                const float lx = cv[ (size_t)i * 13 ], ly = cv[ (size_t)i * 13 + 1 ];
                rminx = std::min( rminx, -lx ); rmaxx = std::max( rmaxx, -lx );
                rminz = std::min( rminz, ly ); rmaxz = std::max( rmaxz, ly );
            }
            const float gx0 = hx0, gx1 = hx0 + ( W - 1 ) * cell, gz0 = hz0, gz1 = hz0 + ( H - 1 ) * cell;
            const bool covers = rminx >= gx0 && rmaxx <= gx1 && rminz >= gz0 && rmaxz <= gz1;
            std::printf( "[reef_check] hf vs bake: reef bake ref x [%.1f .. %.1f] z [%.1f .. %.1f] -> %s\n",
                         rminx, rmaxx, rminz, rmaxz, covers ? "inside the hf grid OK" : "NOT covered" );
            if ( !covers ) fail( "hf: grid does not cover the baked reef bbox" );
            (void)chunkTable;
        }
        // the asset next to the reef bake, where fish.inc looks for it
        if ( dumpPath && dumpPath[0] )
        {
            std::string dir( dumpPath );
            const size_t slash = dir.find_last_of( "/\\" );
            const std::string hfPath = ( slash == std::string::npos ? std::string() : dir.substr( 0, slash + 1 ) ) + "twreef_hf.bin";
            FILE* fp = std::fopen( hfPath.c_str(), "rb" );
            if ( !fp ) { std::printf( "  FAIL hf asset not written: %s\n", hfPath.c_str() ); failures ++; }
            else
            {
                std::fseek( fp, 0, SEEK_END );
                const long sz = std::ftell( fp );
                std::fclose( fp );
                if ( (size_t)sz != res.hf.size() ) { std::printf( "  FAIL hf asset size: %ld vs %zu\n", sz, res.hf.size() ); failures ++; }
                else std::printf( "[reef_check] hf asset : %s (%ld bytes) OK\n", hfPath.c_str(), sz );
            }
        }
    }

    // ---- non-finite values (the port must never bake NaN/Inf)
    {
        const float* vf = (const float*)res.twreef.data();
        const size_t nFl = ( res.twreef.size() - 16 - (size_t)res.chunks * 32 ) / 4;
        size_t bad = 0;
        for ( size_t i = 0; i < nFl; i ++ ) if ( !finiteF( vf[ i ] ) ) bad ++;
        if ( bad ) { std::printf( "  FAIL %llu non-finite floats in the bake\n", (unsigned long long)bad ); failures ++; }
    }

    long stInst = -1, stBaked = -1, stChunks = -1, stVerts = -1, stTris = -1;
    std::vector<std::array<double, 9>> stKinds;
    const int kindRows = readStats( statsPath, stInst, stBaked, stChunks, stVerts, stTris, stKinds );
    if ( kindRows > 0 )
    {
        std::printf( "[reef_check] JS ref   : %ld chunks, %ld vertices, %ld triangles, %ld placed, %ld baked\n",
                     stChunks, stVerts, stTris, stInst, stBaked );
        if ( stInst != res.instances ) { std::printf( "  FAIL instance count: C++ %ld vs ref %ld\n", res.instances, stInst ); failures ++; }
        if ( stBaked != res.instancesBaked ) { std::printf( "  FAIL baked instance count: C++ %ld vs ref %ld\n", res.instancesBaked, stBaked ); failures ++; }
        if ( stChunks != res.chunks ) { std::printf( "  FAIL chunk count: C++ %d vs ref %ld\n", res.chunks, stChunks ); failures ++; }
        if ( stVerts != res.vertices ) { std::printf( "  FAIL vertex count: C++ %ld vs ref %ld\n", res.vertices, stVerts ); failures ++; }
        if ( stTris != res.triangles ) { std::printf( "  FAIL triangle count: C++ %ld vs ref %ld\n", res.triangles, stTris ); failures ++; }

        // per model kind: vertex/triangle counts must match exactly; the position/data checksums
        // localise a generator whose math drifted.
        int nvMismatch = 0, ntMismatch = 0, sumMismatch = 0, firstBad = -1;
        const size_t n = std::min( stKinds.size(), res.kindStats.size() );
        for ( size_t i = 0; i < n; i ++ )
        {
            const auto& a = stKinds[ i ];
            const auto& b = res.kindStats[ i ];
            if ( (long)a[3] != b.nv ) { nvMismatch ++; if ( firstBad < 0 ) firstBad = (int)i; }
            if ( (long)a[4] != b.nt ) { ntMismatch ++; if ( firstBad < 0 ) firstBad = (int)i; }
            for ( int c = 0; c < 4; c ++ )
            {
                const double d = std::abs( a[ 5 + c ] - b.sum[ c ] );
                const double scale = std::max( 1.0, std::abs( a[ 5 + c ] ) );
                if ( d > 1e-4 * scale ) { sumMismatch ++; if ( firstBad < 0 ) firstBad = (int)i; break; }
            }
        }
        std::printf( "[reef_check] kinds    : %d compared, nv mismatches %d, nt mismatches %d, sum mismatches %d%s\n",
                     (int)n, nvMismatch, ntMismatch, sumMismatch, firstBad >= 0 ? " (first bad kind listed below)" : "" );
        if ( firstBad >= 0 && firstBad < (int)n )
        {
            const auto& a = stKinds[ (size_t)firstBad ];
            const auto& b = res.kindStats[ (size_t)firstBad ];
            std::printf( "  kind which=%d index=%d type=%d lod=%d: ref nv=%ld nt=%ld | cpp nv=%ld nt=%ld\n",
                         b.which, b.index, b.type, b.lod, (long)a[3], (long)a[4], b.nv, b.nt );
        }
    }

    // ---- per-type instance counts (this is the placement-fidelity verdict: >99% agreement)
    {
        const auto refTypes = readTypes( statsPath );
        if ( !refTypes.empty() && !res.typeCounts.empty() )
        {
            const auto& T = twGen::reef::typeTable();
            long mismatched = 0, refTotal = 0, cppTotal = 0, absDiff = 0;
            int shown = 0;
            for ( const auto& rt : refTypes )
            {
                refTotal += rt.second;
                int idx = -1;
                for ( size_t i = 0; i < T.size(); i ++ ) if ( rt.first == T[ i ].name ) { idx = (int)i; break; }
                const long cpp = ( idx >= 0 && idx < (int)res.typeCounts.size() ) ? res.typeCounts[ (size_t)idx ] : -1;
                cppTotal += cpp;
                const long d = std::abs( cpp - rt.second );
                absDiff += d;
                if ( cpp != rt.second )
                {
                    mismatched ++;
                    if ( shown ++ < 20 ) std::printf( "  type %-14s ref %6ld  cpp %6ld  (%+ld)\n", rt.first.c_str(), rt.second, cpp, cpp - rt.second );
                }
            }
            const double agree = refTotal > 0 ? 100.0 * ( refTotal - std::min( refTotal, absDiff ) ) / refTotal : 0;
            std::printf( "[reef_check] per-type : %ld types, %ld differ, total ref %ld / cpp %ld, agreement %.3f%%\n",
                         (long)refTypes.size(), mismatched, refTotal, cppTotal, agree );
            if ( agree < 99.0 ) { std::printf( "  FAIL instance-set agreement below 99%%\n" ); failures ++; }
            if ( refTotal != res.instances ) { std::printf( "  FAIL total placed instances: cpp %ld vs ref %ld\n", res.instances, refTotal ); failures ++; }
        }
        else std::printf( "[reef_check] per-type : no type rows in %s\n", statsPath );
    }

    if ( !ref.ok ) ;
    // ---- TWREEF01 structural + numeric comparison
    else
    {
        if ( (unsigned)res.chunks != ref.nChunk ) { std::printf( "  FAIL chunk count vs TWREEF01: C++ %d vs ref %u\n", res.chunks, ref.nChunk ); failures ++; }
        if ( (unsigned)res.vertices != ref.nv ) { std::printf( "  FAIL vertex count vs TWREEF01: C++ %ld vs ref %u\n", res.vertices, ref.nv ); failures ++; }
        if ( ref.ni / 3 != (size_t)res.triangles ) { std::printf( "  FAIL triangle count vs TWREEF01: C++ %ld vs ref %llu\n", res.triangles, (unsigned long long)( ref.ni / 3 ) ); failures ++; }

        if ( (unsigned)res.chunks == ref.nChunk && (unsigned)res.vertices == ref.nv && ref.ni == (size_t)( res.twreef.size() - 16 - (size_t)res.chunks * 32 ) / 4 )
        {
            const size_t nv = ref.nv;
            const float* cvf = (const float*)( res.twreef.data() + 16 + (size_t)res.chunks * 32 );
            double maxDiff[13];
            for ( int c = 0; c < 13; c ++ ) maxDiff[ c ] = 0;
            size_t nOver = 0, firstOver = 0;
            const double tol = 1e-4;
            for ( size_t i = 0; i < nv; i ++ )
            {
                bool over = false;
                for ( int c = 0; c < 13; c ++ )
                {
                    const double d = std::abs( (double)cvf[ i * 13 + c ] - (double)ref.vf[ i * 13 + c ] );
                    if ( d > maxDiff[ c ] ) maxDiff[ c ] = d;
                    if ( d > tol ) over = true;
                }
                if ( over ) { if ( nOver == 0 ) firstOver = i; nOver ++ ; }
            }
            static const char* names[13] = { "px","py","pz","nx","ny","nz","ar","ag","ab","hf","occ","sid","seed" };
            std::printf( "[reef_check] per-field max |diff| (C++ vs JS ref):\n    ");
            for ( int c = 0; c < 13; c ++ ) std::printf( "%s=%.2e%s", names[ c ], maxDiff[ c ], ( c % 5 == 4 ) ? "\n    " : "  " );
            std::printf( "\n" );
            double worst = 0;
            for ( int c = 0; c < 13; c ++ ) worst = std::max( worst, maxDiff[ c ] );
            if ( nOver )
            {
                std::printf( "  FAIL %llu of %llu vertices exceed %g (first at vertex %llu)\n",
                             (unsigned long long)nOver, (unsigned long long)nv, tol, (unsigned long long)firstOver );
                failures ++;
            }
            else std::printf( "[reef_check] numeric: all %llu vertices within %g (worst %.2e) OK\n", (unsigned long long)nv, tol, worst );

            // index buffers (materially identical ordering expected)
            const size_t ni = ref.ni;
            const unsigned int* cidx = (const unsigned int*)( res.twreef.data() + 16 + (size_t)res.chunks * 32 + (size_t)res.vertices * 13 * 4 );
            size_t iDiff = 0;
            for ( size_t i = 0; i < ni; i ++ ) if ( cidx[ i ] != ref.idx[ i ] ) iDiff ++;
            if ( iDiff ) { std::printf( "  FAIL index buffers differ in %llu of %llu entries\n", (unsigned long long)iDiff, (unsigned long long)ni ); failures ++; }
            else std::printf( "[reef_check] indices  : all %llu match OK\n", (unsigned long long)ni );

            // chunk table boxes
            double maxBoxDiff = 0;
            for ( unsigned int c = 0; c < ref.nChunk; c ++ )
            {
                const float* a = (const float*)( ref.chunkTable + (size_t)c * 32 );
                const float* b = (const float*)( res.twreef.data() + 16 + (size_t)c * 32 );
                for ( int k = 0; k < 4; k ++ ) maxBoxDiff = std::max( maxBoxDiff, std::abs( (double)a[ k ] - (double)b[ k ] ) );
                if ( *(const unsigned int*)( ref.chunkTable + (size_t)c * 32 + 16 ) != *(const unsigned int*)( res.twreef.data() + 16 + (size_t)c * 32 + 16 ) )
                    { std::printf( "  FAIL chunk %u start index differs\n", c ); failures ++; }
                if ( *(const unsigned int*)( ref.chunkTable + (size_t)c * 32 + 20 ) != *(const unsigned int*)( res.twreef.data() + 16 + (size_t)c * 32 + 20 ) )
                    { std::printf( "  FAIL chunk %u index count differs\n", c ); failures ++; }
            }
            std::printf( "[reef_check] chunk table: max box diff %.2e %s\n", maxBoxDiff, maxBoxDiff <= 1e-3 ? "OK" : "FAIL" );
            if ( maxBoxDiff > 1e-3 ) failures ++;
        }
        else { std::printf( "  (skipping per-vertex comparison: counts differ)\n" ); }
    }

    // ---- M2 extended bake (runtime default): review camera + bay-foreground layer -----------------
    {
        const ULONGLONG t1 = GetTickCount64();
        twGen::ReefResult ext = twGen::generateReef( 7, dumpPath, true );
        const double secs = ( GetTickCount64() - t1 ) / 1000.0;
        std::printf( "\n[reef_check] extended bake (runtime default): %d chunks, %ld vertices, %ld triangles, %.2f MB in %.2f s\n",
                     ext.chunks, ext.vertices, ext.triangles, ext.twreef.size() / 1048576.0, secs );
        std::printf( "[reef_check] extended instances: %ld = %ld review-camera + %ld bay foreground (%ld placed)\n",
                     ext.instancesBaked, ext.instancesBakedBase, ext.instancesBakedBay, ext.instances );
        if ( !ext.extended || ext.instancesBaked != ext.instancesBakedBase + ext.instancesBakedBay || ext.instancesBakedBay <= 0 )
        { std::printf( "  FAIL extended bake header/flags\n" ); failures ++; }
        if ( ext.instancesBakedBase != res.instancesBaked || ext.chunks <= res.chunks )
        { std::printf( "  FAIL extended bake dropped the review layer or added no chunks\n" ); failures ++; }
        {
            const float* vf = (const float*)ext.twreef.data();
            const size_t nFl = ( ext.twreef.size() - 16 - (size_t)ext.chunks * 32 ) / 4;
            size_t bad = 0;
            for ( size_t i = 0; i < nFl; i ++ ) if ( !finiteF( vf[ i ] ) ) bad ++;
            if ( bad ) { std::printf( "  FAIL %llu non-finite floats in the extended bake\n", (unsigned long long)bad ); failures ++; }
        }
        // both the review block and the bay foreground box must lie inside the fish floor grid
        {
            const float* cv = (const float*)( ext.twreef.data() + 16 + (size_t)ext.chunks * 32 );
            float rminx = 1e30f, rminz = 1e30f, rmaxx = -1e30f, rmaxz = -1e30f;
            for ( long i = 0; i < ext.vertices; i ++ )
            {
                rminx = std::min( rminx, -cv[ (size_t)i * 13 ] ); rmaxx = std::max( rmaxx, -cv[ (size_t)i * 13 ] );
                rminz = std::min( rminz, cv[ (size_t)i * 13 + 1 ] ); rmaxz = std::max( rmaxz, cv[ (size_t)i * 13 + 1 ] );
            }
            const float gx0 = ext.hfX0, gx1 = ext.hfX0 + ( ext.hfW - 1 ) * ext.hfCell;
            const float gz0 = ext.hfZ0, gz1 = ext.hfZ0 + ( ext.hfH - 1 ) * ext.hfCell;
            const bool covers = rminx >= gx0 && rmaxx <= gx1 && rminz >= gz0 && rmaxz <= gz1;
            std::printf( "[reef_check] extended bbox: ref x [%.1f .. %.1f] z [%.1f .. %.1f] -> %s\n",
                         rminx, rmaxx, rminz, rmaxz, covers ? "inside the hf grid OK" : "NOT covered" );
            if ( !covers ) failures ++;
            // the bay foreground box must actually be covered by the extended bake
            if ( rminx > twGen::reef::BAKE_BAY_X0 || rmaxx < twGen::reef::BAKE_BAY_X1 - 1.0
                 || rminz > twGen::reef::BAKE_BAY_Z0 || rmaxz < twGen::reef::BAKE_BAY_Z1 - 1.0 )
            { std::printf( "  FAIL extended bbox does not cover the bay foreground box\n" ); failures ++; }
        }
        if ( dumpPath && dumpPath[0] )
        {
            std::string dir( dumpPath );
            const size_t slash = dir.find_last_of( "/\\" );
            const std::string hfPath = ( slash == std::string::npos ? std::string() : dir.substr( 0, slash + 1 ) ) + "twreef_hf.bin";
            FILE* fp = std::fopen( hfPath.c_str(), "rb" );
            if ( !fp ) { std::printf( "  FAIL extended hf asset not written: %s\n", hfPath.c_str() ); failures ++; }
            else
            {
                std::fseek( fp, 0, SEEK_END );
                const long sz = std::ftell( fp );
                std::fclose( fp );
                if ( (size_t)sz != ext.hf.size() ) { std::printf( "  FAIL extended hf asset size: %ld vs %zu\n", sz, ext.hf.size() ); failures ++; }
                else std::printf( "[reef_check] extended write: %s + twreef_hf.bin (%ld bytes) OK\n", dumpPath, sz );
            }
        }
    }

    std::printf( "\n[reef_check] %s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s" );
    return failures ? 1 : 0;
}