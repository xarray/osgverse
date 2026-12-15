// Reference island data.
//
// The WebGPU demo does not use an analytic island: it bakes a 2048 x 2048 height field from a
// hand-authored ridge skeleton (ten polylines), slope-aligned erosion noise, sea cliffs, wave-cut
// platforms, sea stacks and a tuned beach profile. Re-deriving that by hand would never match, so
// the field is baked once by the demo's own generator (tidewater_ref_src/bake_terrain.mjs) and
// shipped here as raw binary.
//
// Layout: 32-byte header ("TWTERR01", res, res, size, origin, maskCount, pad) followed by
// res*res int16 heights in centimetres, then one res*res uint8 plane per mask:
// rock, sand, path, gully, seagrass, rubble, scarp.
//
// Coordinates are the demo's own: x east, y == reference z (south positive), sea level 0.

#ifndef TW_TERRAIN_DATA_INC
#define TW_TERRAIN_DATA_INC

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "gen/tw_gen_terrain.h"

namespace twTerrain
{
    static const int   RES    = 2048;
    static const float SIZE   = 2048.0f;
    static const float ORIGIN = -1024.0f;   // world coordinate of texel (0,0)'s corner

    enum Mask { MASK_ROCK = 0, MASK_SAND, MASK_PATH, MASK_GULLY,
                MASK_SEAGRASS, MASK_RUBBLE, MASK_SCARP, MASK_COUNT };

    static std::vector<short>          g_height;
    static std::vector<unsigned char>  g_mask[MASK_COUNT];
    static bool  g_loaded = false;
    static float g_minH = -90.0f, g_maxH = 0.0f;

    inline bool load(const std::string& path)
    {
        FILE* fp = std::fopen(path.c_str(), "rb");
        if (!fp)
        {
            OSG_WARN << "[Tidewater] terrain data missing: " << path << std::endl;
            return false;
        }
        char header[32];
        if (std::fread(header, 1, 32, fp) != 32 || std::memcmp(header, "TWTERR01", 8) != 0)
        {
            std::fclose(fp);
            OSG_WARN << "[Tidewater] terrain data has a bad header: " << path << std::endl;
            return false;
        }
        const int res = *(const int*)(header + 8);
        if (res != RES)
        {
            std::fclose(fp);
            OSG_WARN << "[Tidewater] terrain data is " << res << "^2, expected " << RES << std::endl;
            return false;
        }

        const size_t n = (size_t)RES * RES;
        g_height.resize(n);
        if (std::fread(g_height.data(), sizeof(short), n, fp) != n)
        {
            std::fclose(fp);
            return false;
        }
        for (int m = 0; m < MASK_COUNT; ++m)
        {
            g_mask[m].resize(n);
            if (std::fread(g_mask[m].data(), 1, n, fp) != n)
            {
                // Older bakes carry fewer planes; keep whatever arrived and zero the rest.
                std::memset(g_mask[m].data(), 0, n);
                break;
            }
        }
        std::fclose(fp);

        g_minH = 1e9f; g_maxH = -1e9f;
        for (size_t i = 0; i < n; ++i)
        {
            const float h = g_height[i] * 0.01f;
            if (h < g_minH) g_minH = h;
            if (h > g_maxH) g_maxH = h;
        }
        g_loaded = true;
        OSG_NOTICE << "[Tidewater] terrain loaded " << RES << "^2, height " << g_minH
                   << " .. " << g_maxH << " m" << std::endl;
        return true;
    }

    // ------------------------------------------------------------------ runtime generation
    // The baked file above is a cache. The authoritative source is the reference project's own
    // generator (TerrainData.js), ported to gen/tw_gen_terrain.h; it produces the identical field
    // from a seed, so a checkout without the 226 MB asset drop still gets the real island.
    inline bool generate(int seed = 7, double* genSeconds = 0)
    {
        const osg::Timer* dummy = 0; (void)dummy;
        twGen::TerrainResult r = twGen::generateTerrain(seed);
        const size_t n = (size_t)RES * RES;
        if (r.heightCm.size() != n) return false;
        g_height = r.heightCm;
        for (int m = 0; m < MASK_COUNT; ++m)
        {
            if (r.mask[m].size() != n) return false;
            g_mask[m] = r.mask[m];
        }
        g_minH = r.minH; g_maxH = r.maxH;
        g_loaded = true;
        OSG_NOTICE << "[Tidewater] terrain generated from code, seed " << seed << ": " << RES
                   << "^2, height " << g_minH << " .. " << g_maxH << " m" << std::endl;
        return true;
    }

    // Writes the same TWTERR01 layout load() reads, so a generated field can be baked to disk and
    // diffed against a reference bake (this is what --bake-assets uses).
    inline bool save(const std::string& path)
    {
        if (!g_loaded) return false;
        FILE* fp = std::fopen(path.c_str(), "wb");
        if (!fp) return false;
        char header[32]; std::memset(header, 0, sizeof(header));
        std::memcpy(header, "TWTERR01", 8);
        *(int*)(header + 8) = RES; *(int*)(header + 12) = RES;
        *(int*)(header + 16) = (int)SIZE; *(float*)(header + 20) = ORIGIN;
        *(int*)(header + 24) = MASK_COUNT; *(int*)(header + 28) = 0;
        std::fwrite(header, 1, 32, fp);
        std::fwrite(g_height.data(), sizeof(short), g_height.size(), fp);
        for (int m = 0; m < MASK_COUNT; ++m) std::fwrite(g_mask[m].data(), 1, g_mask[m].size(), fp);
        std::fclose(fp);
        return true;
    }
    // Bilinear sample of the height field, metres above sea level. Outside the domain the demo
    // itself returns deep water, and so do we.
    inline float height(float x, float y)
    {
        if (!g_loaded) return -90.0f;
        const float fx = (x - ORIGIN) / (SIZE / RES) - 0.5f;
        const float fy = (y - ORIGIN) / (SIZE / RES) - 0.5f;
        if (fx < 0.0f || fy < 0.0f || fx >= RES - 1 || fy >= RES - 1) return -90.0f;
        const int i = (int)fx, j = (int)fy;
        const float tx = fx - i, ty = fy - j;
        const size_t k = (size_t)j * RES + i;
        const float a = g_height[k] * 0.01f,          b = g_height[k + 1] * 0.01f;
        const float c = g_height[k + RES] * 0.01f,    d = g_height[k + RES + 1] * 0.01f;
        return (a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + d * tx) * ty;
    }

    // Bilinear sample of one mask plane, 0..1.
    inline float mask(int which, float x, float y)
    {
        if (!g_loaded || which < 0 || which >= MASK_COUNT) return 0.0f;
        const std::vector<unsigned char>& m = g_mask[which];
        if (m.empty()) return 0.0f;
        const float fx = (x - ORIGIN) / (SIZE / RES) - 0.5f;
        const float fy = (y - ORIGIN) / (SIZE / RES) - 0.5f;
        if (fx < 0.0f || fy < 0.0f || fx >= RES - 1 || fy >= RES - 1) return 0.0f;
        const int i = (int)fx, j = (int)fy;
        const float tx = fx - i, ty = fy - j;
        const size_t k = (size_t)j * RES + i;
        const float a = m[k],       b = m[k + 1];
        const float c = m[k + RES], d = m[k + RES + 1];
        return ((a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + d * tx) * ty)
               * (1.0f / 255.0f);
    }
}

#endif
