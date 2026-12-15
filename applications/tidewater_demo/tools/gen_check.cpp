// gen_check.cpp -- numeric acceptance harness for the C++17 terrain port.
//
// Calls twGen::generateTerrain(7), loads the reference bake produced by the original JS
// generator (build/ref/terrain_2048.raw), then compares the height field and all seven mask
// planes pixel by pixel.
//
// Run from the OSG workspace root (D:\BaiduSyncdisk\wmj_work\XJ\OSG):
//   .\osgverse\applications\tidewater_demo\tools\gen_check.exe
//
// Exit code 0 = within tolerance, 1 = out of tolerance, 2 = reference file problem.

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../gen/tw_gen_terrain.h"

static const int kRes = 2048;
static const size_t N = (size_t)kRes * kRes;
static const char* kRaw = "build/ref/terrain_2048.raw";

int main()
{
    using namespace twGen;

    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    TerrainResult gen = generateTerrain( 7 );
    const std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
    const double genMs = std::chrono::duration<double, std::milli>( t1 - t0 ).count();

    FILE* fp = std::fopen( kRaw, "rb" );
    if ( !fp )
    {
        std::printf( "FAIL: cannot open %s -- run from the OSG workspace root\n", kRaw );
        return 2;
    }
    unsigned char header[32];
    if ( std::fread( header, 1, 32, fp ) != 32 || std::memcmp( header, "TWTERR01", 8 ) != 0 )
    {
        std::printf( "FAIL: bad reference header\n" );
        std::fclose( fp );
        return 2;
    }
    int refRes = 0, refRes2 = 0, refSize = 0, refMasks = 0;
    float refOrigin = 0;
    std::memcpy( &refRes,   header + 8, 4 );
    std::memcpy( &refRes2,  header + 12, 4 );
    std::memcpy( &refSize,  header + 16, 4 );
    std::memcpy( &refOrigin, header + 20, 4 );
    std::memcpy( &refMasks, header + 24, 4 );
    if ( refRes != kRes || refRes2 != kRes || refMasks != 7 )
    {
        std::printf( "FAIL: unexpected reference header (res %d/%d, masks %d)\n",
                     refRes, refRes2, refMasks );
        std::fclose( fp );
        return 2;
    }

    std::vector<short> refH( N );
    if ( std::fread( refH.data(), sizeof( short ), N, fp ) != N )
    {
        std::printf( "FAIL: truncated reference heights\n" );
        std::fclose( fp );
        return 2;
    }
    std::vector<unsigned char> refMask[7];
    for ( int m = 0; m < 7; ++m )
    {
        refMask[m].resize( N );
        if ( std::fread( refMask[m].data(), 1, N, fp ) != N )
        {
            std::printf( "FAIL: truncated reference mask %d\n", m );
            std::fclose( fp );
            return 2;
        }
    }
    std::fclose( fp );

    const double heightWithinPct = 99.99; // share of pixels that must be within 1 cm
    const int    heightMaxTol = 3;        // cm
    const int    maskMaxTol = 1;
    const double maskMismatchPct = 0.01;
    bool pass = true;

    std::printf( "== twGen generateTerrain(7) vs %s ==\n", kRaw );
    std::printf( "reference header: res %d size %d origin %.1f masks %d\n",
                 refRes, refSize, refOrigin, refMasks );
    std::printf( "generated: minH %.2f m  maxH %.2f m  rockSites %d\n",
                 gen.minH, gen.maxH, (int)gen.rockSites.size() );
    std::printf( "gen time: %.1f ms (single thread)\n", genMs );

    // ---- heights
    long long sumAbs = 0;
    int maxAbs = 0;
    long long over1 = 0, over3 = 0;
    for ( size_t i = 0; i < N; ++i )
    {
        const int d = std::abs( (int)gen.heightCm[i] - (int)refH[i] );
        sumAbs += d;
        if ( d > maxAbs ) maxAbs = d;
        if ( d > 1 ) ++over1;
        if ( d > 3 ) ++over3;
    }
    const double meanAbs = (double)sumAbs / (double)N;
    const double withinPct = 100.0 * ( 1.0 - (double)over1 / (double)N );
    std::printf( "heights: max|d| %d cm  mean|d| %.5f cm  within1cm %.6f%%  over1cm %lld  over3cm %lld\n",
                 maxAbs, meanAbs, withinPct, over1, over3 );
    if ( withinPct < heightWithinPct )
    {
        std::printf( "  FAIL: only %.5f%% of pixels are within 1 cm (need %.2f%%)\n",
                     withinPct, heightWithinPct );
        pass = false;
    }
    if ( maxAbs > heightMaxTol )
    {
        std::printf( "  FAIL: max height delta %d cm > %d cm\n", maxAbs, heightMaxTol );
        pass = false;
    }

    // ---- masks (rock, sand, path, gully, seagrass, rubble, scarp)
    const char* names[7] = { "rock", "sand", "path", "gully", "seagrass", "rubble", "scarp" };
    for ( int m = 0; m < 7; ++m )
    {
        const std::vector<unsigned char>& ref = refMask[m];
        const std::vector<unsigned char>& cur = gen.mask[m];
        int mx = 0;
        long long mism = 0;
        for ( size_t i = 0; i < N; ++i )
        {
            const int d = std::abs( (int)cur[i] - (int)ref[i] );
            if ( d > mx ) mx = d;
            if ( d != 0 ) ++mism;
        }
        const double mismPct = 100.0 * (double)mism / (double)N;
        const bool ok = ( mx <= maskMaxTol ) && ( mismPct < maskMismatchPct );
        std::printf( "mask %-9s: max|d| %d  mismatch %lld (%.6f%%) %s\n",
                     names[m], mx, mism, mismPct, ok ? "ok" : "FAIL" );
        if ( mx > maskMaxTol )
        {
            std::printf( "  FAIL: mask %s max delta %d > %d\n", names[m], mx, maskMaxTol );
            pass = false;
        }
        if ( mismPct >= maskMismatchPct )
        {
            std::printf( "  FAIL: mask %s mismatch %.6f%% >= %.4f%%\n",
                         names[m], mismPct, maskMismatchPct );
            pass = false;
        }
    }

    if ( genMs > 8000.0 )
    {
        std::printf( "  FAIL: generation took %.1f ms (limit 8000 ms)\n", genMs );
        pass = false;
    }

    std::printf( "RESULT: %s\n", pass ? "PASS" : "FAIL" );
    return pass ? 0 : 1;
}
