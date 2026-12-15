// fish_check.cpp -- generates the fish geometry + group layout with the C++ runtime generator
// (gen/tw_gen_fish.h) and compares it against the headless reference bake produced by
// reference/tools_gen_fish.mjs (build/ref/twfish.bin + build/ref/twfish_groups.txt).
//
//   fish_check.exe                 generate (terrain seed 7), write build/gen_assets/reef/twfish.bin
//                                  + twfish_groups.txt and compare against the reference
//   fish_check.exe --no-dump       same, without writing the assets
//   fish_check.exe <ref.bin> <ref.txt> <dumpDir>
//
// Exit code 0 = every check passes (bin byte-identical or <= 1e-5 per vertex with identical
// nv/ni, groups field-identical), non-zero = a mismatch (the report says which).
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#pragma comment( lib, "psapi.lib" )

#include "../gen/tw_gen_fish.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
struct RefBin
{
    bool ok = false;
    unsigned int nS = 0;
    const unsigned char* d = nullptr;
    size_t size = 0;
    struct Lod { unsigned int nv = 0, ni = 0, vo = 0, io = 0; };
    std::vector<std::string> names;
    std::vector<Lod> lods; // nS * 4
};

RefBin loadRef( const char* path )
{
    RefBin r;
    FILE* fp = std::fopen( path, "rb" );
    if ( ! fp ) return r;
    std::fseek( fp, 0, SEEK_END );
    const long size = std::ftell( fp );
    std::fseek( fp, 0, SEEK_SET );
    std::vector<unsigned char>* buf = new std::vector<unsigned char>( (size_t)size );
    if ( std::fread( buf->data(), 1, buf->size(), fp ) != buf->size() ) { std::fclose( fp ); delete buf; return r; }
    std::fclose( fp );
    if ( size < 16 || std::memcmp( buf->data(), "TWFISH01", 8 ) != 0 ) { delete buf; return r; }
    std::memcpy( &r.nS, buf->data() + 8, 4 );
    const size_t speciesBytes = 24, lodBytes = 16;
    const size_t lodTable = 16 + (size_t)r.nS * speciesBytes;
    if ( lodTable + (size_t)r.nS * 4 * lodBytes > buf->size() ) { delete buf; return r; }
    for ( unsigned int i = 0; i < r.nS; ++i )
    {
        char nm[ 17 ];
        std::memcpy( nm, buf->data() + 16 + (size_t)i * speciesBytes, 16 );
        nm[ 16 ] = 0;
        r.names.push_back( nm );
    }
    for ( unsigned int i = 0; i < r.nS; ++i )
        for ( int l = 0; l < 4; ++l )
        {
            RefBin::Lod lod;
            const unsigned char* e = buf->data() + lodTable + ( (size_t)i * 4 + l ) * lodBytes;
            std::memcpy( &lod.nv, e, 4 ); std::memcpy( &lod.ni, e + 4, 4 );
            std::memcpy( &lod.vo, e + 8, 4 ); std::memcpy( &lod.io, e + 12, 4 );
            r.lods.push_back( lod );
        }
    r.d = buf->data();  // leaked on purpose: the buffers live for the whole run
    r.size = buf->size();
    r.ok = true;
    return r;
}

struct Generated
{
    bool ok = false;
    unsigned int nS = 0;
    std::vector<std::string> names;
    struct Lod { unsigned int nv = 0, ni = 0, vo = 0, io = 0; };
    std::vector<Lod> lods;
    const std::vector<unsigned char>* bin = nullptr;
};

Generated parseGenerated( const std::vector<unsigned char>& b )
{
    Generated g;
    if ( b.size() < 16 || std::memcmp( b.data(), "TWFISH01", 8 ) != 0 ) return g;
    std::memcpy( &g.nS, b.data() + 8, 4 );
    const size_t speciesBytes = 24, lodBytes = 16;
    const size_t lodTable = 16 + (size_t)g.nS * speciesBytes;
    if ( lodTable + (size_t)g.nS * 4 * lodBytes > b.size() ) return g;
    for ( unsigned int i = 0; i < g.nS; ++i )
    {
        char nm[ 17 ];
        std::memcpy( nm, b.data() + 16 + (size_t)i * speciesBytes, 16 );
        nm[ 16 ] = 0;
        g.names.push_back( nm );
    }
    for ( unsigned int i = 0; i < g.nS; ++i )
        for ( int l = 0; l < 4; ++l )
        {
            Generated::Lod lod;
            const unsigned char* e = b.data() + lodTable + ( (size_t)i * 4 + l ) * lodBytes;
            std::memcpy( &lod.nv, e, 4 ); std::memcpy( &lod.ni, e + 4, 4 );
            std::memcpy( &lod.vo, e + 8, 4 ); std::memcpy( &lod.io, e + 12, 4 );
            g.lods.push_back( lod );
        }
    g.bin = &b;
    g.ok = true;
    return g;
}

std::vector<std::vector<std::string>> readGroups( const std::string& text )
{
    std::vector<std::vector<std::string>> rows;
    size_t pos = 0;
    while ( pos < text.size() )
    {
        size_t eol = text.find( '\n', pos );
        if ( eol == std::string::npos ) eol = text.size();
        std::string line = text.substr( pos, eol - pos );
        pos = eol + 1;
        while ( ! line.empty() && ( line.back() == '\r' || line.back() == ' ' ) ) line.pop_back();
        if ( line.empty() || line[ 0 ] == '#' ) continue;
        std::vector<std::string> f;
        size_t i = 0;
        while ( i < line.size() )
        {
            while ( i < line.size() && ( line[ i ] == ' ' || line[ i ] == '\t' ) ) ++i;
            size_t j = i;
            while ( j < line.size() && line[ j ] != ' ' && line[ j ] != '\t' ) ++j;
            if ( j > i ) f.push_back( line.substr( i, j - i ) );
            i = j;
        }
        rows.push_back( f );
    }
    return rows;
}

// The group table is the reference's 29 layout fields plus the trailing anatomy model column
// (Fish.js sp.model, see gen/tw_gen_fish.h / fish.inc): 30 fields. Field 29 is a string.
const char* const FIELD_NAMES[ 30 ] = {
    "name", "count", "x", "z", "r", "bandMin", "bandMax", "mode", "lenMin", "lenMax",
    "cruise", "maxSpeed", "burst", "accel", "sep", "nbr", "wSep", "wAli", "wCoh", "wGoal",
    "flee", "depthA", "depthB", "homeRadius", "amp", "freqA", "freqB", "ceiling", "minDepth",
    "model"
};
}

// The tool is usually launched from the tools directory (the build line cds there), so a relative
// "build/..." path is resolved against the workspace root by walking the parents.
std::string resolveInput( const std::string& rel )
{
    const char* const pre[] = { "", "../../../../", "../../../", "../../", "../" };
    for ( const char* p : pre )
    {
        const std::string s = std::string( p ) + rel;
        FILE* f = std::fopen( s.c_str(), "rb" );
        if ( f ) { std::fclose( f ); return s; }
    }
    return rel;
}
std::string resolveOutputDir( const std::string& rel )
{
    const char* const pre[] = { "", "../../../../", "../../../", "../../", "../" };
    for ( const char* p : pre )
    {
        const std::string base = std::string( p );
        if ( GetFileAttributesA( ( base + "build/ref" ).c_str() ) != INVALID_FILE_ATTRIBUTES )
            return base + rel;
    }
    return rel;
}

int main( int argc, char** argv )
{
    std::string refBinPath = resolveInput( "build/ref/twfish.bin" );
    std::string refTxtPath = resolveInput( "build/ref/twfish_groups.txt" );
    std::string dumpDir = resolveOutputDir( "build/gen_assets/reef" );
    if ( argc >= 4 ) { refBinPath = argv[ 1 ]; refTxtPath = argv[ 2 ]; dumpDir = argv[ 3 ]; }
    else if ( argc >= 2 && std::strcmp( argv[ 1 ], "--no-dump" ) == 0 ) dumpDir.clear();

    std::printf( "[fish_check] reference %s + %s\n", refBinPath.c_str(), refTxtPath.c_str() );
    const RefBin ref = loadRef( refBinPath.c_str() );
    std::printf( "[fish_check] reference: %u species, %.2f MB%s\n", ref.nS, ref.size / 1048576.0,
                 ref.ok ? "" : " (INVALID)" );
    int refGroups = 0, refIndividuals = 0;
    std::vector<std::vector<std::string>> refRows;
    {
        FILE* fp = std::fopen( refTxtPath.c_str(), "rb" );
        if ( fp )
        {
            std::string text;
            char buf[ 4096 ];
            size_t n;
            while ( ( n = std::fread( buf, 1, sizeof( buf ), fp ) ) > 0 ) text.append( buf, n );
            std::fclose( fp );
            refRows = readGroups( text );
            refGroups = (int)refRows.size();
            for ( const auto& r : refRows ) if ( r.size() >= 2 ) refIndividuals += std::atoi( r[ 1 ].c_str() );
        }
        else std::printf( "[fish_check] cannot open reference groups table %s\n", refTxtPath.c_str() );
    }

    const ULONGLONG t0 = GetTickCount64();
    twGen::FishResult res = twGen::generateFish( 7 );
    const double genSeconds = ( GetTickCount64() - t0 ) / 1000.0;
    PROCESS_MEMORY_COUNTERS pmc;
    std::memset( &pmc, 0, sizeof( pmc ) );
    GetProcessMemoryInfo( GetCurrentProcess(), &pmc, sizeof( pmc ) );
    std::printf( "[fish_check] C++      : %d species, %d groups, %d individuals, %.3f MB, %ld verts, "
                 "%ld tris in %.2f s (peak %.0f MB)\n",
                 res.species, res.groups, res.individuals, res.bin.size() / 1048576.0,
                 res.vertices, res.triangles, genSeconds, pmc.PeakWorkingSetSize / 1048576.0 );

    int failures = 0;
    if ( ! dumpDir.empty() )
    {
        CreateDirectoryA( dumpDir.c_str(), nullptr );
        std::string p = std::string( dumpDir ) + "/twfish.bin";
        FILE* fp = std::fopen( p.c_str(), "wb" );
        if ( fp ) { std::fwrite( res.bin.data(), 1, res.bin.size(), fp ); std::fclose( fp );
                    std::printf( "[fish_check] wrote %s\n", p.c_str() ); }
        p = std::string( dumpDir ) + "/twfish_groups.txt";
        fp = std::fopen( p.c_str(), "wb" );
        if ( fp ) { std::fwrite( res.groupsText.data(), 1, res.groupsText.size(), fp ); std::fclose( fp );
                    std::printf( "[fish_check] wrote %s\n", p.c_str() ); }
    }

    // ---- geometry: nv / ni per species and LOD, then the vertex bytes
    const Generated gen = parseGenerated( res.bin );
    std::printf( "\n[fish_check] geometry (nv / triangles), C++ vs reference\n" );
    std::printf( "%-13s %-22s %-22s %-22s %-22s %s\n", "species", "LOD0", "LOD1", "LOD2", "LOD3", "" );
    double maxVertDiff = 0, maxIdxDiff = 0;
    int nvMismatch = 0, niMismatch = 0, byteDiff = 0;
    if ( ! gen.ok || ! ref.ok ) { std::printf( "  cannot parse one of the streams\n" ); failures ++; }
    else
    {
        if ( gen.nS != ref.nS ) { std::printf( "  species count %u vs %u\n", gen.nS, ref.nS ); failures ++; }
        const unsigned int nS = std::min( gen.nS, ref.nS );
        for ( unsigned int m = 0; m < nS; ++m )
        {
            char row[ 256 ];
            int o = std::snprintf( row, sizeof( row ), "%-13s", gen.names[ (size_t)m ].c_str() );
            for ( int l = 0; l < 4; ++l )
            {
                const Generated::Lod& a = gen.lods[ (size_t)m * 4 + l ];
                const RefBin::Lod& b = ref.lods[ (size_t)m * 4 + l ];
                o += std::snprintf( row + o, sizeof( row ) - (size_t)o, " %6u/%-6u %6u/%-6u",
                                    a.nv, a.ni / 3, b.nv, b.ni / 3 );
                if ( a.nv != b.nv ) nvMismatch ++;
                if ( a.ni != b.ni ) niMismatch ++;
            }
            std::printf( "%s\n", row );
        }
        // vertex values: same nv/ni are required for this comparison to mean anything
        if ( nvMismatch == 0 && niMismatch == 0 )
        {
            for ( unsigned int m = 0; m < nS; ++m )
                for ( int l = 0; l < 4; ++l )
                {
                    const Generated::Lod& a = gen.lods[ (size_t)m * 4 + l ];
                    const RefBin::Lod& b = ref.lods[ (size_t)m * 4 + l ];
                    const size_t vf = (size_t)a.nv * 13;
                    const float* va = (const float*)( gen.bin->data() + a.vo );
                    const float* vb = (const float*)( ref.d + b.vo );
                    for ( size_t i = 0; i < vf; ++i )
                    {
                        const double d = std::abs( (double)va[ i ] - (double)vb[ i ] );
                        if ( d > maxVertDiff ) maxVertDiff = d;
                        if ( va[ i ] != vb[ i ] ) byteDiff ++;
                    }
                    const unsigned int* ia = (const unsigned int*)( gen.bin->data() + a.io );
                    const unsigned int* ib = (const unsigned int*)( ref.d + b.io );
                    for ( unsigned int i = 0; i < a.ni; ++i )
                    {
                        const double d = std::abs( (double)ia[ i ] - (double)ib[ i ] );
                        if ( d > maxIdxDiff ) maxIdxDiff = d;
                    }
                }
        }
        std::printf( "\n[fish_check] bin: %zu vs %zu bytes, %s; %d of %zu float values differ, "
                     "max vertex |diff| %.3g (%.3g relative), max index diff %.0f\n",
                     res.bin.size(), ref.size,
                     ( res.bin.size() == ref.size && std::memcmp( res.bin.data(), ref.d, ref.size ) == 0 ) ? "BYTE IDENTICAL" : "differs",
                     byteDiff, (size_t)res.vertices * 13, maxVertDiff, maxVertDiff / 4.0, maxIdxDiff );
        if ( res.bin.size() != ref.size ) failures ++;
        if ( nvMismatch || niMismatch ) { std::printf( "[fish_check] FAIL: %d nv / %d ni mismatches\n", nvMismatch, niMismatch ); failures ++; }
        if ( maxVertDiff > 1e-5 ) { std::printf( "[fish_check] FAIL: vertex diff %.3g > 1e-5\n", maxVertDiff ); failures ++; }
        if ( maxIdxDiff != 0 ) { std::printf( "[fish_check] FAIL: index buffers differ\n" ); failures ++; }
    }

    // ---- group table
    const std::vector<std::vector<std::string>> genRows = readGroups( res.groupsText );
    std::printf( "\n[fish_check] groups: %d vs %d rows, %d vs %d individuals\n",
                 (int)genRows.size(), refGroups, res.individuals, refIndividuals );
    if ( (int)genRows.size() != refGroups ) { std::printf( "[fish_check] FAIL: group count\n" ); failures ++; }
    if ( res.individuals != refIndividuals ) { std::printf( "[fish_check] FAIL: individual count\n" ); failures ++; }
    {
        // every row must carry the 30th (model) column; a 29-field table is the old, broken layout
        int badRefRows = 0, badGenRows = 0, emptyModels = 0;
        for ( const auto& r : refRows ) if ( r.size() != 30 ) badRefRows ++;
        for ( const auto& r : genRows )
        {
            if ( r.size() != 30 ) badGenRows ++;
            else if ( r[ 29 ].empty() ) emptyModels ++;
        }
        if ( badRefRows || badGenRows || emptyModels )
        {
            std::printf( "[fish_check] FAIL: group table field count: %d bad reference rows, %d bad generated "
                         "rows, %d empty model columns (expected 30 fields)\n", badRefRows, badGenRows, emptyModels );
            failures ++;
        }
        else std::printf( "[fish_check] group table: 30 fields per row (29 reference layout fields + model)\n" );
        double maxFieldDiff[ 30 ] = { 0 };
        int fieldMismatch[ 30 ] = { 0 };
        int textDiff = 0;
        const size_t rows = std::min( genRows.size(), refRows.size() );
        for ( size_t i = 0; i < rows; ++i )
        {
            const std::vector<std::string>& a = genRows[ i ];
            const std::vector<std::string>& b = refRows[ i ];
            if ( a.size() != b.size() ) { textDiff ++; continue; }
            for ( size_t f = 0; f < b.size(); ++f )
            {
                if ( a[ f ] == b[ f ] ) continue;
                textDiff ++;
                // numeric field: track the magnitude of the difference
                char* ea = nullptr; char* eb = nullptr;
                const double va = std::strtod( a[ f ].c_str(), &ea );
                const double vb = std::strtod( b[ f ].c_str(), &eb );
                if ( ( *ea == 0 ) && ( *eb == 0 ) && ( f >= 2 ) )
                {
                    const double d = std::abs( va - vb );
                    if ( d > maxFieldDiff[ f ] ) maxFieldDiff[ f ] = d;
                }
                else fieldMismatch[ f ] ++;
            }
        }
        std::printf( "[fish_check] group table: %d token differences over %zu rows\n", textDiff, rows );
        for ( int f = 0; f < 30; ++f )
        {
            if ( maxFieldDiff[ f ] > 0 || fieldMismatch[ f ] > 0 )
                std::printf( "  %-10s max |diff| %.6g, %d non-numeric/exact mismatches\n",
                             FIELD_NAMES[ f ], maxFieldDiff[ f ], fieldMismatch[ f ] );
        }
        double worst = 0;
        for ( int f = 0; f < 30; ++f ) worst = std::max( worst, maxFieldDiff[ f ] );
        int nBad = 0;
        for ( int f = 0; f < 30; ++f ) nBad += fieldMismatch[ f ];
        if ( nBad || worst > 1e-3 )
        {
            std::printf( "[fish_check] FAIL: %d exact mismatches, worst numeric |diff| %.3g\n", nBad, worst );
            failures ++;
        }
        else std::printf( "[fish_check] group table: fields identical to %.3g (printed precision 1e-4)\n", worst );
    }

    // ---- group field 0 / 1 exact (species name, count) are covered above; report the totals
    std::printf( "\n[fish_check] %s (%.2f s)\n", failures == 0 ? "PASS" : "FAIL", genSeconds );
    return failures == 0 ? 0 : 1;
}
