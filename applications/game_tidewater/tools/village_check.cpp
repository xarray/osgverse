// village_check.cpp -- generate the village with gen/tw_gen_village.h and diff it against the
// reference bake produced by reference/tools_gen_village.mjs (build/ref/twvillage.bin).
//
// Build (from osgverse/applications/tidewater_demo/tools):
//   cl /nologo /EHsc /MD /O2 /std:c++17 /I.. village_check.cpp /Fe:village_check.exe
// Run:
//   village_check [reference.bin] [--write generated.bin]
// The default reference path is <repo>/build/ref/twvillage.bin (four levels up from tools/).
//
// Pass criteria: TWV1 parses, chunk count/names/material ids/per-chunk vertex+index counts and the
// totals are identical, and every vertex float differs by at most 1e-4. Exit 0 pass, 1 fail,
// 2 unusable input.

#include "gen/tw_gen_village.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
struct Chunk
{
    std::string name;
    int mat = 0;
    unsigned vOff = 0, vCount = 0, idxOff = 0, idxCount = 0;
};
struct Bin
{
    std::vector<Chunk> chunks;
    unsigned totalVerts = 0, totalIdx = 0;
    std::vector<float> verts;  // 11 floats per vertex
    std::vector<unsigned> idx;
    size_t bytes = 0;
    bool ok = false;
};

bool parseBin( const std::vector<unsigned char>& data, Bin& out )
{
    out = Bin();
    out.bytes = data.size();
    if ( data.size() < 16 || std::memcmp( data.data(), "TWV1", 4 ) != 0 ) return false;
    size_t o = 4;
    auto u32 = [&]( size_t& off ) { unsigned v; std::memcpy( &v, data.data() + off, 4 ); off += 4; return v; };
    const unsigned chunkCount = u32( o );
    out.totalVerts = u32( o );
    out.totalIdx = u32( o );
    for ( unsigned i = 0; i < chunkCount; ++i )
    {
        if ( o >= data.size() ) return false;
        Chunk c;
        const unsigned nlen = data[o++];
        if ( o + nlen + 1 + 16 > data.size() ) return false;
        c.name.assign( (const char*)data.data() + o, nlen ); o += nlen;
        c.mat = (int)data[o++];
        c.vOff = u32( o ); c.vCount = u32( o ); c.idxOff = u32( o ); c.idxCount = u32( o );
        out.chunks.push_back( c );
    }
    const size_t vtxStart = o, idxStart = vtxStart + (size_t)out.totalVerts * 44;
    if ( idxStart + (size_t)out.totalIdx * 4 > data.size() ) return false;
    out.verts.resize( (size_t)out.totalVerts * 11 );
    std::memcpy( out.verts.data(), data.data() + vtxStart, (size_t)out.totalVerts * 44 );
    out.idx.resize( out.totalIdx );
    std::memcpy( out.idx.data(), data.data() + idxStart, (size_t)out.totalIdx * 4 );
    out.ok = true;
    return true;
}

bool loadBin( const std::string& path, Bin& out )
{
    FILE* fp = std::fopen( path.c_str(), "rb" );
    if ( !fp ) return false;
    std::fseek( fp, 0, SEEK_END );
    const long size = std::ftell( fp );
    std::fseek( fp, 0, SEEK_SET );
    if ( size <= 0 ) { std::fclose( fp ); return false; }
    std::vector<unsigned char> data( (size_t)size );
    const bool readOk = std::fread( data.data(), 1, data.size(), fp ) == data.size();
    std::fclose( fp );
    return readOk && parseBin( data, out );
}

void printBinStats( const char* label, const Bin& b )
{
    std::printf( "  %-10s %2zu chunks, %6u vertices, %6u triangles, %8zu bytes\n", label,
                 b.chunks.size(), b.totalVerts, b.totalIdx / 3, b.bytes );
    for ( const Chunk& c : b.chunks )
        std::printf( "    %-10s mat %d  vOff %6u vCount %6u  idxOff %6u idxCount %6u (%5u tris)\n",
                     c.name.c_str(), c.mat, c.vOff, c.vCount, c.idxOff, c.idxCount, c.idxCount / 3 );
}
}  // namespace

int main( int argc, char** argv )
{
    std::string refPath = "../../../../build/ref/twvillage.bin";
    std::string writePath;
    for ( int i = 1; i < argc; ++i )
    {
        const std::string a = argv[i];
        if ( a == "--write" && i + 1 < argc ) writePath = argv[++i];
        else refPath = a;
    }

    // ------------------------------------------------------------------ generate
    const clock_t t0 = std::clock();
    twGen::VillageResult gen = twGen::generateVillage( 7 );
    const double genSec = (double)( std::clock() - t0 ) / CLOCKS_PER_SEC;
    std::printf( "[village_check] generated: %d chunks, %ld vertices, %ld triangles, %zu bytes in %.3f s\n",
                 gen.chunks, gen.vertices, gen.triangles, gen.bin.size(), genSec );
    if ( !writePath.empty() )
    {
        FILE* f = std::fopen( writePath.c_str(), "wb" );
        if ( f ) { std::fwrite( gen.bin.data(), 1, gen.bin.size(), f ); std::fclose( f ); }
    }

    // ------------------------------------------------------------------ load reference / parse both
    Bin ref;
    if ( !loadBin( refPath, ref ) )
    {
        std::printf( "[village_check] FAIL: cannot read reference TWV1 file '%s'\n", refPath.c_str() );
        std::printf( "[village_check] (run 'node reference/tools_gen_village.mjs' from the repo root first)\n" );
        return 2;
    }
    Bin out;
    if ( !parseBin( gen.bin, out ) )
    {
        std::printf( "[village_check] FAIL: generated buffer does not parse as TWV1\n" );
        return 2;
    }
    std::printf( "[village_check] reference '%s'\n", refPath.c_str() );
    printBinStats( "reference", ref );
    printBinStats( "generated", out );

    // ------------------------------------------------------------------ structural comparison
    int failures = 0;
    auto fail = [&]( const char* fmt, ... )
    {
        ++failures;
        std::printf( "  MISMATCH: " );
        va_list ap; va_start( ap, fmt );
        std::vprintf( fmt, ap );
        va_end( ap );
        std::printf( "\n" );
    };
    if ( ref.chunks.size() != out.chunks.size() ) fail( "chunk count %zu vs %zu", ref.chunks.size(), out.chunks.size() );
    if ( ref.totalVerts != out.totalVerts ) fail( "total vertices %u vs %u", ref.totalVerts, out.totalVerts );
    if ( ref.totalIdx != out.totalIdx ) fail( "total indices %u vs %u", ref.totalIdx, out.totalIdx );
    const size_t nc = std::min( ref.chunks.size(), out.chunks.size() );
    for ( size_t i = 0; i < nc; ++i )
    {
        const Chunk& a = ref.chunks[i]; const Chunk& b = out.chunks[i];
        if ( a.name != b.name ) fail( "chunk %zu name '%s' vs '%s'", i, a.name.c_str(), b.name.c_str() );
        if ( a.mat != b.mat ) fail( "chunk %s material id %d vs %d", a.name.c_str(), a.mat, b.mat );
        if ( a.vCount != b.vCount ) fail( "chunk %s vCount %u vs %u", a.name.c_str(), a.vCount, b.vCount );
        if ( a.idxCount != b.idxCount ) fail( "chunk %s idxCount %u vs %u", a.name.c_str(), a.idxCount, b.idxCount );
    }

    // ------------------------------------------------------------------ vertex / index comparison
    double maxAbs = 0.0, maxPos = 0.0, maxNrm = 0.0, maxTint = 0.0, maxUv = 0.0;
    size_t maxVert = 0, maxComp = 0;
    const size_t nv = std::min( (size_t)ref.totalVerts, (size_t)out.totalVerts );
    for ( size_t v = 0; v < nv; ++v )
        for ( size_t c = 0; c < 11; ++c )
        {
            const double d = std::fabs( (double)ref.verts[v * 11 + c] - (double)out.verts[v * 11 + c] );
            if ( d > maxAbs ) { maxAbs = d; maxVert = v; maxComp = c; }
            if ( c < 3 ) maxPos = std::max( maxPos, d );
            else if ( c < 6 ) maxNrm = std::max( maxNrm, d );
            else if ( c < 9 ) maxTint = std::max( maxTint, d );
            else maxUv = std::max( maxUv, d );
        }
    size_t idxDiff = 0;
    for ( size_t i = 0; i < std::min( ref.idx.size(), out.idx.size() ); ++i )
        if ( ref.idx[i] != out.idx[i] ) ++idxDiff;

    static const char* compNames[11] = { "px", "py", "pz", "nx", "ny", "nz", "tintR", "tintG", "tintB", "u", "v" };
    std::printf( "[village_check] per-vertex max |diff| = %.9g (vertex %zu component %s); position %.3g, normal %.3g, tint %.3g, uv %.3g\n",
                 maxAbs, maxVert, compNames[maxComp], maxPos, maxNrm, maxTint, maxUv );
    std::printf( "[village_check] index entries differing: %zu / %zu\n", idxDiff, std::min( ref.idx.size(), out.idx.size() ) );

    const double TOL = 1e-4;
    if ( maxAbs > TOL ) fail( "per-vertex max |diff| %.9g > %.3g", maxAbs, TOL );
    if ( idxDiff != 0 ) fail( "%zu index entries differ", idxDiff );

    if ( failures )
    {
        std::printf( "[village_check] FAIL (%d mismatch%s)\n", failures, failures == 1 ? "" : "es" );
        return 1;
    }
    std::printf( "[village_check] PASS: %zu chunks / %u vertices / %u triangles, max |diff| %.3g <= %.3g, generated in %.3f s\n",
                 out.chunks.size(), out.totalVerts, out.totalIdx / 3, maxAbs, TOL, genSec );
    return 0;
}
