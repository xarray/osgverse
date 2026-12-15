// cloud_check.cpp -- acceptance harness for the C++17 cloud-map port.
//
// Generates the three maps the tidewater demo loads, writes them to build/gen_assets/clouds/
// (same bytes the .raw loaders read), and prints the evidence:
//   * size and byte count against the loader contract
//   * per-channel min / max / mean and the count of non-finite intermediates
//   * tiling: per channel, max |first column - last column| (and rows) as the wrap seam, next to
//     the largest step between neighbouring columns (rows) anywhere inside the same map. A periodic
//     field steps across the wrap by at most the same amount it steps inside; that ratio, not the
//     absolute number, is the tiling proof.
//   * wall time per map and total
// It also exports cloudmap R as an 8-bit grayscale PNG for visual inspection.
//
// Run from the OSG workspace root (D:\BaiduSyncdisk\wmj_work\XJ\OSG):
//   .\osgverse\applications\tidewater_demo\tools\cloud_check.exe
//
// Exit code 0 = all checks pass, 1 = a check failed, 2 = file output problem.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "../gen/tw_gen_cloud.h"

namespace
{
const char* kOutDir = "build/gen_assets/clouds";

bool writeBytes(const std::string& path, const void* data, size_t bytes)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) { std::printf("FAIL: cannot open %s for writing\n", path.c_str()); return false; }
    const size_t got = std::fwrite(data, 1, bytes, f);
    std::fclose(f);
    if (got != bytes) { std::printf("FAIL: short write to %s\n", path.c_str()); return false; }
    return true;
}

// ------------------------------------------------------------------ PNG writer (8-bit gray)
// zlib stream in stored (uncompressed deflate) blocks: no external dependency, pixels are the raw
// map values, nothing is filtered or resampled. PNG and zlib multi-byte fields are big-endian.

uint32_t crcTable[256];
bool crcReady = false;

void crcInit()
{
    for (uint32_t n = 0; n < 256; ++n)
    {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crcTable[n] = c;
    }
    crcReady = true;
}

uint32_t crc32Of(const unsigned char* data, size_t n, uint32_t seed)
{
    uint32_t c = seed;
    for (size_t i = 0; i < n; ++i) c = crcTable[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    return c;
}

void putBE32(std::vector<unsigned char>& v, uint32_t x)
{
    v.push_back((unsigned char)((x >> 24) & 0xFFu));
    v.push_back((unsigned char)((x >> 16) & 0xFFu));
    v.push_back((unsigned char)((x >> 8) & 0xFFu));
    v.push_back((unsigned char)(x & 0xFFu));
}

void putChunk(std::vector<unsigned char>& png, const char* type, const std::vector<unsigned char>& payload)
{
    putBE32(png, (uint32_t)payload.size());
    const size_t start = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), payload.begin(), payload.end());
    const uint32_t c = crc32Of(png.data() + start, png.size() - start, 0xFFFFFFFFu) ^ 0xFFFFFFFFu;
    putBE32(png, c);
}

bool writeGrayPng(const std::string& path, int w, int h, const std::vector<unsigned char>& gray)
{
    if (!crcReady) crcInit();
    std::vector<unsigned char> raw;
    raw.reserve((size_t)(w + 1) * h);
    for (int y = 0; y < h; ++y)
    {
        raw.push_back(0);   // filter type: none
        raw.insert(raw.end(), gray.begin() + (size_t)y * w, gray.begin() + (size_t)(y + 1) * w);
    }
    std::vector<unsigned char> z;
    z.push_back(0x78); z.push_back(0x01);   // CMF/FLG, 32K window, check bits valid
    size_t pos = 0;
    while (pos < raw.size())
    {
        const size_t n = (raw.size() - pos > 65535u) ? 65535u : (raw.size() - pos);
        const bool last = (pos + n) >= raw.size();
        z.push_back((unsigned char)(last ? 1 : 0));
        z.push_back((unsigned char)(n & 0xFFu));
        z.push_back((unsigned char)((n >> 8) & 0xFFu));
        z.push_back((unsigned char)(~n & 0xFFu));
        z.push_back((unsigned char)((~n >> 8) & 0xFFu));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    }
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw.size(); ++i) { a = (a + raw[i]) % 65521u; b = (b + a) % 65521u; }
    putBE32(z, (b << 16) | a);

    std::vector<unsigned char> png;
    const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    png.insert(png.end(), sig, sig + 8);
    std::vector<unsigned char> ihdr;
    putBE32(ihdr, (uint32_t)w); putBE32(ihdr, (uint32_t)h);
    ihdr.push_back(8); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    putChunk(png, "IHDR", ihdr);
    putChunk(png, "IDAT", z);
    putChunk(png, "IEND", std::vector<unsigned char>());
    return writeBytes(path, png.data(), png.size());
}

// ------------------------------------------------------------------ statistics

struct ChanStats
{
    int lo = 255, hi = 0;
    double sum = 0.0;
    long long n = 0;
};

void accumulate(ChanStats& s, unsigned char v)
{
    if (v < s.lo) s.lo = v;
    if (v > s.hi) s.hi = v;
    s.sum += (double)v;
    ++s.n;
}

const char* kChan[4] = { "R", "G", "B", "A" };

void printChannels(const std::vector<unsigned char>& rgba, int channels)
{
    for (int c = 0; c < channels; ++c)
    {
        ChanStats s;
        for (size_t i = (size_t)c; i < rgba.size(); i += (size_t)channels) accumulate(s, rgba[i]);
        std::printf("    %s min %3d  max %3d  mean %8.4f\n", kChan[c], s.lo, s.hi,
                    s.n ? s.sum / (double)s.n : 0.0);
    }
}

// Per channel: the wrap seam (first|last column, first|last row) and the largest step between
// neighbouring columns / rows anywhere inside the map. For a periodic field the wrap is just one
// more step of the same field, so it must not exceed the largest interior step; that ratio is the
// tiling proof (an absolute threshold only works for band-limited maps, see the port report).
struct Seam2D
{
    int xSeam[4] = { 0, 0, 0, 0 }, ySeam[4] = { 0, 0, 0, 0 };
    int xStep[4] = { 0, 0, 0, 0 }, yStep[4] = { 0, 0, 0, 0 };
};

Seam2D seam2D(const std::vector<unsigned char>& rgba, int w, int h, int channels)
{
    Seam2D s;
    for (int y = 0; y < h; ++y)
        for (int c = 0; c < channels; ++c)
        {
            const size_t row = (size_t)y * (size_t)w * (size_t)channels;
            const int d = std::abs((int)rgba[row + (size_t)c]
                                 - (int)rgba[row + (size_t)(w - 1) * (size_t)channels + (size_t)c]);
            if (d > s.xSeam[c]) s.xSeam[c] = d;
        }
    for (int x = 0; x < w; ++x)
        for (int c = 0; c < channels; ++c)
        {
            const int d = std::abs((int)rgba[(size_t)x * (size_t)channels + (size_t)c]
                - (int)rgba[((size_t)(h - 1) * (size_t)w + (size_t)x) * (size_t)channels + (size_t)c]);
            if (d > s.ySeam[c]) s.ySeam[c] = d;
        }
    for (int y = 0; y < h; ++y)
        for (int c = 0; c < channels; ++c)
        {
            const size_t row = (size_t)y * (size_t)w * (size_t)channels;
            for (int x = 1; x < w; ++x)
            {
                const int d = std::abs((int)rgba[row + (size_t)x * (size_t)channels + (size_t)c]
                                     - (int)rgba[row + (size_t)(x - 1) * (size_t)channels + (size_t)c]);
                if (d > s.xStep[c]) s.xStep[c] = d;
            }
        }
    for (int y = 1; y < h; ++y)
        for (int c = 0; c < channels; ++c)
        {
            const size_t row = (size_t)y * (size_t)w * (size_t)channels;
            for (int x = 0; x < w; ++x)
            {
                const int d = std::abs((int)rgba[row + (size_t)x * (size_t)channels + (size_t)c]
                                     - (int)rgba[row - (size_t)w * (size_t)channels
                                                + (size_t)x * (size_t)channels + (size_t)c]);
                if (d > s.yStep[c]) s.yStep[c] = d;
            }
        }
    return s;
}

void printSeam2D(const Seam2D& s, int channels)
{
    for (int c = 0; c < channels; ++c)
    {
        const double rx = s.xStep[c] ? (double)s.xSeam[c] / (double)s.xStep[c] : 0.0;
        const double ry = s.yStep[c] ? (double)s.ySeam[c] / (double)s.yStep[c] : 0.0;
        std::printf("    %s wrap x %3d (largest interior step %3d, ratio %.2f)   wrap y %3d (step %3d, ratio %.2f)\n",
                    kChan[c], s.xSeam[c], s.xStep[c], rx, s.ySeam[c], s.yStep[c], ry);
    }
}

// The same for the 3D volume: seam between slice 0 and N-1 (z), row 0 and N-1 (y), column 0 and N-1
// (x), against the largest neighbouring step on that axis.
struct Seam3D
{
    int seam[3][4] = { { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } };
    int step[3][4] = { { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } };
};

Seam3D seam3D(const std::vector<unsigned char>& v, int n)
{
    Seam3D s;
    const int channels = 4;
    for (int z = 0; z < n; ++z)
        for (int y = 0; y < n; ++y)
            for (int c = 0; c < channels; ++c)
            {
                const size_t row = (((size_t)z * n + (size_t)y) * n) * 4u;
                int d = std::abs((int)v[row + (size_t)c]
                               - (int)v[row + (size_t)(n - 1) * 4u + (size_t)c]);
                if (d > s.seam[0][c]) s.seam[0][c] = d;
                for (int x = 1; x < n; ++x)
                {
                    d = std::abs((int)v[row + (size_t)x * 4u + (size_t)c]
                               - (int)v[row + (size_t)(x - 1) * 4u + (size_t)c]);
                    if (d > s.step[0][c]) s.step[0][c] = d;
                }
            }
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x)
            for (int c = 0; c < channels; ++c)
            {
                const size_t i0 = ((size_t)z * n) * n * 4u + (size_t)x * 4u + (size_t)c;
                const size_t i1 = ((size_t)z * n + (size_t)(n - 1)) * n * 4u + (size_t)x * 4u + (size_t)c;
                int d = std::abs((int)v[i0] - (int)v[i1]);
                if (d > s.seam[1][c]) s.seam[1][c] = d;
                for (int y = 1; y < n; ++y)
                {
                    const size_t a = ((size_t)z * n + (size_t)y) * n * 4u + (size_t)x * 4u + (size_t)c;
                    d = std::abs((int)v[a] - (int)v[a - (size_t)n * 4u]);
                    if (d > s.step[1][c]) s.step[1][c] = d;
                }
            }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            for (int c = 0; c < channels; ++c)
            {
                const size_t i0 = ((size_t)y * n + (size_t)x) * 4u + (size_t)c;
                const size_t i1 = ((size_t)(n - 1) * n + (size_t)y) * n * 4u + (size_t)x * 4u + (size_t)c;
                int d = std::abs((int)v[i0] - (int)v[i1]);
                if (d > s.seam[2][c]) s.seam[2][c] = d;
                for (int z = 1; z < n; ++z)
                {
                    const size_t a = ((size_t)z * n + (size_t)y) * n * 4u + (size_t)x * 4u + (size_t)c;
                    d = std::abs((int)v[a] - (int)v[a - (size_t)n * (size_t)n * 4u]);
                    if (d > s.step[2][c]) s.step[2][c] = d;
                }
            }
    return s;
}

void printSeam3D(const Seam3D& s)
{
    const char* axis[3] = { "x", "y", "z" };
    for (int a = 0; a < 3; ++a)
        for (int c = 0; c < 4; ++c)
        {
            const double r = s.step[a][c] ? (double)s.seam[a][c] / (double)s.step[a][c] : 0.0;
            std::printf("    %s wrap %s %3d (largest interior step %3d, ratio %.2f)\n", kChan[c],
                        axis[a], s.seam[a][c], s.step[a][c], r);
        }
}

bool report2D(const char* label, const twGen::TexResult& r, const twGen::CloudStats& st,
              double ms, int channels, bool& pass)
{
    const size_t expect = (size_t)r.w * (size_t)r.h * 4u;
    std::printf("== %s: %dx%d, %zu bytes (loader expects %zu) ==\n", label, r.w, r.h, r.rgba.size(),
                expect);
    std::printf("    time %.1f ms   non-finite intermediates %lld\n", ms, st.nonFinite);
    if (r.rgba.size() != expect) { std::printf("    FAIL: wrong byte count\n"); pass = false; }
    if (st.nonFinite != 0) { std::printf("    FAIL: non-finite intermediates\n"); pass = false; }
    printChannels(r.rgba, channels);
    const Seam2D s = seam2D(r.rgba, r.w, r.h, channels);
    printSeam2D(s, channels);
    return true;
}

}  // namespace

int main()
{
    using namespace twGen;
    std::error_code ec;
    std::filesystem::create_directories(kOutDir, ec);
    bool pass = true;
    CloudStats stMap, stWeather, stShape;
    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();

    const std::chrono::steady_clock::time_point m0 = std::chrono::steady_clock::now();
    const TexResult cloudMap = generateCloudMap(2048, &stMap);
    const double mapMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m0).count();

    const std::chrono::steady_clock::time_point w0 = std::chrono::steady_clock::now();
    const TexResult weather = generateCloudWeather(1024, &stWeather);
    const double weatherMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count();

    const std::chrono::steady_clock::time_point w5 = std::chrono::steady_clock::now();
    const TexResult weather512 = generateCloudWeather(512);
    const double weather512Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w5).count();

    const std::chrono::steady_clock::time_point s0 = std::chrono::steady_clock::now();
    const std::vector<unsigned char> shape = generateCloudShape64(&stShape);
    const double shapeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count();

    const double totalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("cloud port: OpenMP %s, total %.1f ms\n\n",
#if defined(_OPENMP)
                "on",
#else
                "off",
#endif
                totalMs);

    report2D("cloudmap", cloudMap, stMap, mapMs, 4, pass);
    const std::string mapPath = std::string(kOutDir) + "/cloudmap_2048.raw";
    if (!writeBytes(mapPath, cloudMap.rgba.data(), cloudMap.rgba.size())) pass = false;
    else std::printf("    wrote %s\n", mapPath.c_str());
    std::vector<unsigned char> red((size_t)cloudMap.w * (size_t)cloudMap.h);
    for (size_t i = 0; i < red.size(); ++i) red[i] = cloudMap.rgba[i * 4u];
    const std::string pngPath = std::string(kOutDir) + "/cloudmap_R.png";
    if (!writeGrayPng(pngPath, cloudMap.w, cloudMap.h, red)) pass = false;
    else std::printf("    wrote %s (cloudmap R, 8-bit grayscale)\n", pngPath.c_str());
    std::printf("\n");

    report2D("weather", weather, stWeather, weatherMs, 4, pass);
    // SkyProClouds.js PRESET bakes the weather map at 1024^2 (weather.resolution). The current
    // textures.inc / twLoadCloudWeather reads 512^2, so both samplings are emitted.
    const std::string weatherPath = std::string(kOutDir) + "/weather_1024.raw";
    if (!writeBytes(weatherPath, weather.rgba.data(), weather.rgba.size())) pass = false;
    else std::printf("    wrote %s\n", weatherPath.c_str());
    const std::string weather512Path = std::string(kOutDir) + "/weather_512.raw";
    if (!writeBytes(weather512Path, weather512.rgba.data(), weather512.rgba.size())) pass = false;
    else std::printf("    wrote %s (compat: twLoadCloudWeather currently reads 512^2, %.1f ms)\n",
                     weather512Path.c_str(), weather512Ms);
    std::printf("\n");

    std::printf("== cloudshape64: 64x64x64, %zu bytes (loader expects %zu) ==\n", shape.size(),
                (size_t)64 * 64 * 64 * 4);
    std::printf("    time %.1f ms   non-finite intermediates %lld\n", shapeMs, stShape.nonFinite);
    if (shape.size() != (size_t)64 * 64 * 64 * 4) { std::printf("    FAIL: wrong byte count\n"); pass = false; }
    if (stShape.nonFinite != 0) { std::printf("    FAIL: non-finite intermediates\n"); pass = false; }
    printChannels(shape, 4);
    printSeam3D(seam3D(shape, 64));
    const std::string shapePath = std::string(kOutDir) + "/cloudshape64.raw";
    if (!writeBytes(shapePath, shape.data(), shape.size())) pass = false;
    else std::printf("    wrote %s\n", shapePath.c_str());
    std::printf("\n");

    if (totalMs > 25000.0)
    {
        std::printf("FAIL: generation took %.1f ms (limit 25000 ms)\n", totalMs);
        pass = false;
    }
    std::printf("RESULT: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
