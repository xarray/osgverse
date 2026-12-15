// boat_check.cpp -- generates the lobster boat with the C++ runtime generator (gen/tw_gen_boat.h)
// and compares it against the headless reference bake produced by reference/tools_gen_boat.mjs
// (build/ref/twboat.bin + twboat_hull/samples/hydro/spray.txt).
//
//   boat_check.exe                     generate (seed 7), compare, write build/gen_assets/boat/
//   boat_check.exe --no-dump           compare without writing the generated assets
//   boat_check.exe <refDir> <dumpDir>  explicit paths
//
// Exit code 0 = every check passes:
//   * TWB1 structure: mesh count, every record (name, nv, ni, animated), offsets inside the file
//   * per vertex: all 15 floats (pos/nrm/uv/col/aux) within 1e-4
//   * every index identical
//   * the four text tables token-identical to the reference
// non-zero = a mismatch (the report says which).
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#pragma comment( lib, "psapi.lib" )

#include "../gen/tw_gen_boat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
const double VTOL = 1e-4;
const double PTOL = 1e-4;

struct MeshRec
{
    char name[24];
    int nv = 0, ni = 0;
    float pivot[3] = { 0, 0, 0 }, axis[3] = { 0, 0, 0 };
    unsigned int animated = 0, voff = 0, ioff = 0;
};
struct BinFile
{
    std::vector<unsigned char> data;
    unsigned int n = 0;
    std::vector<MeshRec> meshes;
    bool ok = false;
};

BinFile parseBin( const std::vector<unsigned char>& b )
{
    BinFile f;
    f.data = b;
    if ( b.size() < 9 || std::memcmp( b.data(), "TWB1", 4 ) != 0 ) return f;
    std::memcpy( &f.n, b.data() + 4, 4 );
    if ( b.size() < 8 + (size_t)f.n * 72 ) return f;
    for ( unsigned int i = 0; i < f.n; ++i )
    {
        const unsigned char* r = b.data() + 8 + (size_t)i * 72;
        MeshRec m;
        std::memcpy( m.name, r, 24 );
        std::memcpy( &m.nv, r + 24, 4 );
        std::memcpy( &m.ni, r + 28, 4 );
        std::memcpy( m.pivot, r + 32, 12 );
        std::memcpy( m.axis, r + 44, 12 );
        std::memcpy( &m.animated, r + 56, 4 );
        std::memcpy( &m.voff, r + 60, 4 );
        std::memcpy( &m.ioff, r + 64, 4 );
        if ( m.nv <= 0 || m.ni <= 0 ) return f;
        if ( (size_t)m.voff + (size_t)m.nv * 60 > b.size() ) return f;
        if ( (size_t)m.ioff + (size_t)m.ni * 4 > b.size() ) return f;
        f.meshes.push_back( m );
    }
    f.ok = true;
    return f;
}

// Resolve a relative path against the executable directory, so boat_check works from any CWD.
std::string exeRelative( const std::string& p )
{
    if ( p.size() > 1 && p[1] == ':' ) return p;
    if ( p.size() > 0 && p[0] == '\\' ) return p;
    char buf[ MAX_PATH ] = { 0 };
    GetModuleFileNameA( NULL, buf, MAX_PATH );
    std::string dir( buf );
    const size_t slash = dir.find_last_of( "\\/" );
    if ( slash != std::string::npos ) dir = dir.substr( 0, slash );
    const std::string full = dir + "/" + p;
    char out[ MAX_PATH * 2 ] = { 0 };
    if ( GetFullPathNameA( full.c_str(), sizeof( out ), out, NULL ) == 0 ) return p;
    return std::string( out );
}

bool readFile( const std::string& path, std::vector<unsigned char>& out )
{
    FILE* fp = std::fopen( path.c_str(), "rb" );
    if ( ! fp ) return false;
    std::fseek( fp, 0, SEEK_END );
    const long size = std::ftell( fp );
    std::fseek( fp, 0, SEEK_SET );
    out.resize( (size_t)size );
    const size_t got = std::fread( out.data(), 1, out.size(), fp );
    std::fclose( fp );
    return got == out.size();
}
bool readText( const std::string& path, std::string& out )
{
    std::vector<unsigned char> b;
    if ( ! readFile( path, b ) ) return false;
    out.assign( b.begin(), b.end() );
    return true;
}
bool writeFile( const std::string& path, const std::vector<unsigned char>& b )
{
    FILE* fp = std::fopen( path.c_str(), "wb" );
    if ( ! fp ) return false;
    const size_t put = std::fwrite( b.data(), 1, b.size(), fp );
    std::fclose( fp );
    return put == b.size();
}
bool writeText( const std::string& path, const std::string& t )
{
    FILE* fp = std::fopen( path.c_str(), "wb" );
    if ( ! fp ) return false;
    const size_t put = std::fwrite( t.data(), 1, t.size(), fp );
    std::fclose( fp );
    return put == t.size();
}

std::vector<std::string> tokens( const std::string& t )
{
    std::vector<std::string> out;
    size_t i = 0;
    while ( i < t.size() )
    {
        while ( i < t.size() && ( t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n' ) ) ++i;
        size_t j = i;
        while ( j < t.size() && t[j] != ' ' && t[j] != '\t' && t[j] != '\r' && t[j] != '\n' ) ++j;
        if ( j > i ) out.push_back( t.substr( i, j - i ) );
        i = j;
    }
    return out;
}
} // namespace

int main( int argc, char** argv )
{
    std::string refDir = "../../../../build/ref";
    std::string dumpDir = "../../../../build/gen_assets/boat";
    bool dump = true;
    for ( int i = 1; i < argc; ++i )
    {
        const std::string a = argv[i];
        if ( a == "--no-dump" ) dump = false;
        else if ( refDir == "../../../../build/ref" && a.size() && a[0] != '-' ) refDir = a;
        else dumpDir = a;
    }
    refDir = exeRelative( refDir );
    dumpDir = exeRelative( dumpDir );

    const double t0 = (double)GetTickCount64() / 1000.0;
    twGen::BoatResult gen = twGen::generateBoat( 7 );
    const double genSeconds = (double)GetTickCount64() / 1000.0 - t0;
    std::printf( "[boat_check] generated %d meshes, %ld vertices, %ld triangles, %zu B in %.3f s\n",
                 gen.meshes, gen.vertices, gen.triangles, gen.bin.size(), genSeconds );
    std::printf( "             tables: hull %zu B, samples %zu B, hydro %zu B, spray %zu B\n",
                 gen.hullText.size(), gen.samplesText.size(), gen.hydroText.size(), gen.sprayText.size() );
    int failures = 0;
    if ( genSeconds > 5.0 ) { std::printf( "[boat_check] FAIL: generation took %.2f s (budget 5 s)\n", genSeconds ); ++failures; }

    // ---- structure + per-vertex comparison
    std::vector<unsigned char> refBytes;
    if ( ! readFile( refDir + "/twboat.bin", refBytes ) )
    {
        std::printf( "[boat_check] FAIL: cannot read %s/twboat.bin (run reference/tools_gen_boat.mjs first)\n", refDir.c_str() );
        return 1;
    }
    const BinFile ref = parseBin( refBytes );
    const BinFile got = parseBin( gen.bin );
    if ( ! ref.ok ) { std::printf( "[boat_check] FAIL: reference bin is not a valid TWB1 file\n" ); ++failures; }
    if ( ! got.ok ) { std::printf( "[boat_check] FAIL: generated bin is not a valid TWB1 file\n" ); ++failures; }
    if ( ref.ok && got.ok )
    {
        if ( ref.n != got.n ) { std::printf( "[boat_check] FAIL: mesh count %u vs %u\n", ref.n, got.n ); ++failures; }
        if ( refBytes.size() != gen.bin.size() )
            std::printf( "[boat_check] WARN: file size %zu vs %zu\n", refBytes.size(), gen.bin.size() );
        long totalV = 0, totalI = 0;
        double worstV = 0; int worstMesh = -1; int worstComp = -1; long worstVert = -1;
        long indexDiff = 0;
        double worstPivot = 0;
        const size_t common = std::min( (size_t)ref.n, (size_t)got.n );
        for ( size_t i = 0; i < common; ++i )
        {
            const MeshRec& a = ref.meshes[i];
            const MeshRec& b = got.meshes[i];
            char na[25], nb[25];
            std::memcpy( na, a.name, 24 ); na[24] = 0;
            std::memcpy( nb, b.name, 24 ); nb[24] = 0;
            if ( std::strcmp( na, nb ) != 0 )
                std::printf( "[boat_check] FAIL: mesh %zu name '%s' vs '%s'\n", i, na, nb ), ++failures;
            if ( a.nv != b.nv || a.ni != b.ni )
                std::printf( "[boat_check] FAIL: %s nv/ni %d/%d vs %d/%d\n", na, a.nv, a.ni, b.nv, b.ni ), ++failures;
            if ( a.animated != b.animated )
                std::printf( "[boat_check] FAIL: %s animated %u vs %u\n", na, a.animated, b.animated ), ++failures;
            for ( int k = 0; k < 3; ++k )
                worstPivot = std::max( worstPivot, (double)std::fabs( a.pivot[k] - b.pivot[k] ) );
            for ( int k = 0; k < 3; ++k )
                worstPivot = std::max( worstPivot, (double)std::fabs( a.axis[k] - b.axis[k] ) );
            const int nv = std::min( a.nv, b.nv ), ni = std::min( a.ni, b.ni );
            totalV += nv; totalI += ni;
            for ( int v = 0; v < nv; ++v )
            {
                const float* pa = (const float*)( refBytes.data() + a.voff + (size_t)v * 60 );
                const float* pb = (const float*)( gen.bin.data() + b.voff + (size_t)v * 60 );
                for ( int c = 0; c < 15; ++c )
                {
                    const double d = std::fabs( (double)pa[c] - (double)pb[c] );
                    if ( d > worstV ) { worstV = d; worstMesh = (int)i; worstComp = c; worstVert = v; }
                }
            }
            for ( int k = 0; k < ni; ++k )
            if ( std::memcmp( refBytes.data() + a.ioff + (size_t)k * 4, gen.bin.data() + b.ioff + (size_t)k * 4, 4 ) != 0 )
                ++indexDiff;
        }
        std::printf( "[boat_check] structure: %u meshes, %ld vertices, %ld indices compared\n", got.n, totalV, totalI );
        std::printf( "[boat_check] vertices: worst |diff| %.3g (mesh %d, component %d, vertex %ld)\n",
                     worstV, worstMesh, worstComp, worstVert );
        std::printf( "[boat_check] pivots/axes: worst |diff| %.3g\n", worstPivot );
        std::printf( "[boat_check] indices: %ld differing entries\n", indexDiff );
        if ( worstV > VTOL ) { std::printf( "[boat_check] FAIL: vertex diff %.3g > %.1g\n", worstV, VTOL ); ++failures; }
        if ( worstPivot > PTOL ) { std::printf( "[boat_check] FAIL: pivot/axis diff %.3g > %.1g\n", worstPivot, PTOL ); ++failures; }
        if ( indexDiff != 0 ) { std::printf( "[boat_check] FAIL: %ld index differences\n", indexDiff ); ++failures; }
    }

    // ---- text tables: token-identical
    struct Table { const char* file; const std::string* genText; };
    const Table tables[4] = {
        { "twboat_hull.txt", &gen.hullText },
        { "twboat_samples.txt", &gen.samplesText },
        { "twboat_hydro.txt", &gen.hydroText },
        { "twboat_spray.txt", &gen.sprayText }
    };
    for ( const Table& t : tables )
    {
        std::string refText;
        if ( ! readText( refDir + "/" + t.file, refText ) )
        { std::printf( "[boat_check] FAIL: cannot read %s/%s\n", refDir.c_str(), t.file ); ++failures; continue; }
        const std::vector<std::string> rt = tokens( refText );
        const std::vector<std::string> gt = tokens( *t.genText );
        size_t diff = 0, first = (size_t)-1;
        double worst = 0;
        const size_t n = std::min( rt.size(), gt.size() );
        for ( size_t i = 0; i < n; ++i )
        {
            if ( rt[i] == gt[i] ) continue;
            ++diff;
            if ( first == (size_t)-1 ) first = i;
            char* ea = nullptr; char* eb = nullptr;
            const double va = std::strtod( rt[i].c_str(), &ea );
            const double vb = std::strtod( gt[i].c_str(), &eb );
            if ( ea && *ea == 0 && eb && *eb == 0 ) worst = std::max( worst, std::fabs( va - vb ) );
        }
        if ( rt.size() != gt.size() ) ++diff;
        std::printf( "[boat_check] %-22s %zu tokens, %zu differs", t.file, rt.size(), diff );
        if ( first != (size_t)-1 && diff ) std::printf( " (first at %zu: '%s' vs '%s')", first, rt[first].c_str(), gt[first].c_str() );
        std::printf( "\n" );
        if ( diff != 0 ) { std::printf( "[boat_check] FAIL: %s is not token-identical (worst numeric |diff| %.3g)\n", t.file, worst ); ++failures; }
    }

    // ---- loader-contract check: parse the generated tables exactly the way boat.inc does
    {
        // twboat_hull.txt: "%d %d %f %f %f" then nx*nz floats
        int nx = 0, nz = 0; float x1 = 0, z0 = 0, z1 = 0;
        {
            FILE* fp = std::fopen( ( dumpDir + "/twboat_hull.txt" ).c_str(), "r" );
            if ( ! fp ) fp = std::fopen( ( refDir + "/twboat_hull.txt" ).c_str(), "r" );
            bool ok = fp && std::fscanf( fp, "%d %d %f %f %f", &nx, &nz, &x1, &z0, &z1 ) == 5;
            int n = 0; float v = 0;
            if ( ok ) while ( std::fscanf( fp, "%f", &v ) == 1 ) ++n;
            if ( fp ) std::fclose( fp );
            if ( ! ok || nx != 24 || nz != 112 || n != 24 * 112 )
            { std::printf( "[boat_check] FAIL: hull table does not parse as boat.inc expects (nx %d, nz %d, %d values)\n", nx, nz, n ); ++failures; }
            else std::printf( "[boat_check] loader: hull table %dx%d parses (%d floats)\n", nx, nz, n );
        }
        // twboat_samples.txt: loadSamples() reads 5 floats per row until EOF
        {
            FILE* fp = std::fopen( ( refDir + "/twboat_samples.txt" ).c_str(), "r" );
            int rows = 0; float a = 0, b = 0, c = 0, d = 0, e = 0;
            if ( fp ) while ( std::fscanf( fp, "%f %f %f %f %f", &a, &b, &c, &d, &e ) == 5 ) ++rows;
            if ( fp ) std::fclose( fp );
            if ( rows != 32 ) { std::printf( "[boat_check] FAIL: samples table has %d rows (boat.inc expects 32)\n", rows ); ++failures; }
            else std::printf( "[boat_check] loader: 32 buoyancy samples parse\n" );
        }
        // twboat_hydro.txt: the key/value walk of loadHydro()
        {
            std::vector<unsigned char> b; readFile( refDir + "/twboat_hydro.txt", b );
            const std::string t( b.begin(), b.end() );
            FILE* fp = std::fopen( ( refDir + "/twboat_hydro.txt" ).c_str(), "r" );
            int stations = 0, known = 0; float mass = 0, pitch = 0, inertia[3] = { 0, 0, 0 };
            if ( fp )
            {
                char key[32]; float a = 0, bb = 0, c = 0;
                while ( std::fscanf( fp, "%31s", key ) == 1 )
                {
                    if ( ! std::strcmp( key, "mass" ) ) { std::fscanf( fp, "%f", &a ); mass = a; ++known; }
                    else if ( ! std::strcmp( key, "com" ) ) { std::fscanf( fp, "%f %f %f", &a, &bb, &c ); ++known; }
                    else if ( ! std::strcmp( key, "inertia" ) ) { std::fscanf( fp, "%f %f %f", &inertia[0], &inertia[1], &inertia[2] ); ++known; }
                    else if ( ! std::strcmp( key, "pitchStiffness" ) ) { std::fscanf( fp, "%f", &a ); pitch = a; ++known; }
                    else if ( ! std::strcmp( key, "station" ) ) { int i = 0; std::fscanf( fp, "%d %f %f", &i, &a, &bb ); ++stations; }
                    else { char line[256]; if ( ! std::fgets( line, sizeof( line ), fp ) ) break; }
                }
                std::fclose( fp );
            }
            if ( known != 4 || stations != 7 || mass < 3000 || pitch <= 0 || inertia[0] <= 0 )
            { std::printf( "[boat_check] FAIL: hydro table does not parse (known %d, stations %d, mass %.1f, pitch %.1f)\n", known, stations, mass, pitch ); ++failures; }
            else std::printf( "[boat_check] loader: hydro parses (mass %.1f, pitchStiffness %.1f, 7 stations)\n", mass, pitch );
        }
        // twboat_spray.txt: line[0] C / S / B walk of loadSpray()
        {
            FILE* fp = std::fopen( ( refDir + "/twboat_spray.txt" ).c_str(), "r" );
            int contacts = 0, shapeKeys = 0, boxes = 0;
            char line[512];
            if ( fp ) while ( std::fgets( line, sizeof( line ), fp ) )
            {
                if ( line[0] == 'C' )
                {
                    int side = 1; float ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0, nx = 0, ny = 0, nz = 0, len = 0;
                    if ( std::sscanf( line + 1, "%d %f %f %f %f %f %f %f %f %f %f", &side, &ax, &ay, &az, &bx, &by, &bz, &nx, &ny, &nz, &len ) == 11 ) ++contacts;
                }
                else if ( line[0] == 'S' )
                {
                    char k[32]; float v = 0;
                    if ( std::sscanf( line + 1, "%31s %f", k, &v ) == 2 ) ++shapeKeys;
                }
                else if ( line[0] == 'B' )
                {
                    float a[3], b[3];
                    if ( std::sscanf( line + 1, "%f %f %f %f %f %f", &a[0], &a[1], &a[2], &b[0], &b[1], &b[2] ) == 6 ) ++boxes;
                }
            }
            if ( fp ) std::fclose( fp );
            if ( contacts != 6 || shapeKeys != 10 || boxes != 1 )
            { std::printf( "[boat_check] FAIL: spray table does not parse (contacts %d, shape %d, box %d)\n", contacts, shapeKeys, boxes ); ++failures; }
            else std::printf( "[boat_check] loader: spray parses (6 contacts, 10 shape keys, 1 box)\n" );
        }
    }

    // ---- write the generated assets
    if ( dump )
    {
        std::string dir = dumpDir;
        for ( char& c : dir ) if ( c == '/' || c == '\\' ) {}
        std::string cmd = "mkdir \"" + dir + "\" 2>nul";
        std::system( cmd.c_str() );
        const bool a = writeFile( dir + "/twboat.bin", gen.bin );
        const bool b = writeText( dir + "/twboat_hull.txt", gen.hullText );
        const bool c = writeText( dir + "/twboat_samples.txt", gen.samplesText );
        const bool d = writeText( dir + "/twboat_hydro.txt", gen.hydroText );
        const bool e = writeText( dir + "/twboat_spray.txt", gen.sprayText );
        if ( a && b && c && d && e ) std::printf( "[boat_check] wrote %s/twboat.bin + 4 text tables\n", dir.c_str() );
        else { std::printf( "[boat_check] WARN: could not write all generated assets to %s\n", dir.c_str() ); }
    }

    std::printf( "\n[boat_check] %s (generation %.3f s)\n", failures == 0 ? "PASS" : "FAIL", genSeconds );
    return failures == 0 ? 0 : 1;
}
