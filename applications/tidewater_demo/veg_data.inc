// Baked vegetation placement, straight out of the reference project's own scatter pass
// (reference/src/world/vegetation/Scatter.js, driven the way reference/src/App.js drives it:
// TerrainData -> Village (flattens the house pads) -> Vegetation, i.e. the hasVillage=true branch
// with the village's footprints and boardwalk paths). Every palm, tree, shrub, fern and
// ground-flora texel here is the record the WebGPU demo produces -- nothing on this island is
// placed by a rule of our own. See tmp/m2/forest4/bake_veg_village.mjs for the bake script.
//
// File layout (veg_2048.raw):
//   0   char[8]  'TWVEG01'
//   8   int32    record count
//   12  int32    ground-flora mask resolution
//   16  float    mask origin (m, same on both axes)
//   20  float    mask texel size (m)
//   24  int32    type count
//   28  int32    pad
//   32  ...      records, 44 bytes each: int32 type, then 10 floats
//                (x, y, z, s, sy, yaw, la, l, H, seed)
//   ...          mask, res*res RGBA8: R dune grass, G tall meadow grass, B sea oats, A creeper
#ifndef TW_VEG_DATA_INC
#define TW_VEG_DATA_INC

#include "gen/tw_gen_veg.h"

namespace twVegData
{
// Record type ids, in the order bake_veg.mjs writes them.
enum Type
{
    PALM = 0, TREE, BANANA, SHRUB, YOUNG, FERN, MONSTERA, ELEPHANT, HELICONIA, STRELITZIA,
    TYPE_COUNT
};

static const char* typeName(int t)
{
    static const char* names[TYPE_COUNT] =
    { "palm", "tree", "banana", "shrub", "young palm", "fern", "monstera", "elephant ear",
      "heliconia", "strelitzia" };
    return (t >= 0 && t < TYPE_COUNT) ? names[t] : "?";
}

// The reference is three.js, so its records are Y-up: (x, y) is the height above the sea and z is
// the second ground axis. They are unpacked into the z-up frame the rest of the scene uses --
// x / y horizontal, z the ground height -- so nothing downstream has to remember the swap.
// s / sy scale the plant, yaw its rotation, la the lean azimuth and l the lean amount, H the
// height the reference reports for it.
struct Rec
{
    float x, y, z, s, sy, yaw, la, l, H, seed;
};

static std::vector<Rec> recs[TYPE_COUNT];
static int grassRes = 0;
static float grassOrigin = 0.0f, grassTexel = 1.0f;
static std::vector<unsigned char> grass;   // ground flora: dune / meadow / oats / creeper
static std::vector<unsigned char> land;    // land cover: forest / bare / sand / path

static bool load(const std::string& path)
{
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp) { OSG_WARN << "[Tidewater] no vegetation bake at " << path << std::endl; return false; }

    fseek(fp, 0, SEEK_END);
    long bytes = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    std::vector<unsigned char> blob((size_t)bytes);
    if (fread(blob.data(), 1, blob.size(), fp) != blob.size()) { fclose(fp); return false; }
    fclose(fp);

    if (blob.size() < 32 || memcmp(blob.data(), "TWVEG01", 7) != 0)
    {
        OSG_WARN << "[Tidewater] vegetation bake header is not TWVEG01" << std::endl;
        return false;
    }
    int32_t count = 0, types = 0;
    memcpy(&count, &blob[8], 4);
    memcpy(&grassRes, &blob[12], 4);
    memcpy(&grassOrigin, &blob[16], 4);
    memcpy(&grassTexel, &blob[20], 4);
    memcpy(&types, &blob[24], 4);
    if (types != TYPE_COUNT)
    {
        OSG_WARN << "[Tidewater] vegetation bake has " << types << " types, expected "
                 << (int)TYPE_COUNT << std::endl;
        return false;
    }

    const size_t REC = 4 + 10 * 4;
    size_t off = 32;
    for (int t = 0; t < TYPE_COUNT; ++t) recs[t].clear();
    for (int i = 0; i < count; ++i, off += REC)
    {
        if (off + REC > blob.size()) break;
        int32_t type = 0;
        memcpy(&type, &blob[off], 4);
        if (type < 0 || type >= TYPE_COUNT) continue;
        const float* f = (const float*)&blob[off + 4];
        Rec r;
        // The bake is in reference coordinates (x east, y up, z south). Local x is the reference's
        // -x (see twWorldX in tidewater_main.cpp), and mirroring a heading about the vertical axis
        // negates it, so yaw and lean azimuth flip with the position.
        r.x = twWorldX(f[0]); r.y = f[2]; r.z = f[1]; r.s = f[3]; r.sy = f[4];
        r.yaw = -f[5]; r.la = -f[6]; r.l = f[7]; r.H = f[8]; r.seed = f[9];
        recs[type].push_back(r);
    }
    int32_t blocks = 0;
    memcpy(&blocks, &blob[28], 4);
    const size_t maskBytes = (size_t)grassRes * grassRes * 4;
    if (off + maskBytes > blob.size())
    {
        OSG_WARN << "[Tidewater] vegetation bake is truncated" << std::endl;
        return false;
    }
    grass.assign(blob.begin() + off, blob.begin() + off + maskBytes);
    if (blocks >= 2 && off + 2 * maskBytes <= blob.size())
        land.assign(blob.begin() + off + maskBytes, blob.begin() + off + 2 * maskBytes);

    long total = 0;
    for (int t = 0; t < TYPE_COUNT; ++t)
    {
        total += (long)recs[t].size();
        OSG_NOTICE << "[Tidewater] veg " << typeName(t) << ": " << recs[t].size() << std::endl;
    }
    OSG_NOTICE << "[Tidewater] vegetation bake: " << total << " plants, ground flora "
               << grassRes << "x" << grassRes << " @ " << grassTexel << " m" << std::endl;
    return total > 0;
}

    // ------------------------------------------------------------------ runtime generation
    // The bake above is a cache of the reference's own scatter pass (Scatter.js). When it is
    // absent the same placement is computed here: 65 383 plants and the ground-flora mask are
    // produced from the terrain seed (tw_gen_veg.h carries the village footprints/paths and the
    // 15 pad-flatten edits, so this is the hasVillage=true branch), verified record-for-record
    // byte-identical to the reference bake.
    inline bool generate(int seed = 7)
    {
        twGen::TerrainResult terrain = twGen::generateTerrain(seed);
        twGen::VegResult v = twGen::generateVegetation(terrain, 99, seed);
        for (int t = 0; t < TYPE_COUNT; ++t) recs[t].clear();
        for (size_t i = 0; i < v.type.size() && i < v.rec.size(); ++i)
        {
            const int type = v.type[i];
            if (type < 0 || type >= TYPE_COUNT) continue;
            const std::array<float, 10>& f = v.rec[i];
            Rec r;
            r.x = twWorldX(f[0]); r.y = f[2]; r.z = f[1]; r.s = f[3]; r.sy = f[4];
            r.yaw = -f[5]; r.la = -f[6]; r.l = f[7]; r.H = f[8]; r.seed = f[9];
            recs[type].push_back(r);
        }
        grassRes = v.grassRes; grassOrigin = v.grassOrigin; grassTexel = v.grassTexel;
        grass = v.grass;
        long total = 0;
        for (int t = 0; t < TYPE_COUNT; ++t) total += (long)recs[t].size();
        if (total <= 0) { OSG_WARN << "[Tidewater] vegetation generation produced nothing" << std::endl; return false; }
        OSG_NOTICE << "[Tidewater] vegetation generated from code, seed " << seed << ": " << total
                   << " plants, ground flora " << grassRes << "x" << grassRes << " @ " << grassTexel
                   << " m" << std::endl;
        return true;
    }

    // Writes the TWVEG01 layout load() reads, so --bake-assets can emit the same file.
    inline bool save(const std::string& path)
    {
        long total = 0;
        for (int t = 0; t < TYPE_COUNT; ++t) total += (long)recs[t].size();
        if (total <= 0) return false;
        FILE* fp = std::fopen(path.c_str(), "wb");
        if (!fp) return false;
        char header[32]; std::memset(header, 0, sizeof(header));
        std::memcpy(header, "TWVEG01", 7);
        *(int*)(header + 8) = (int)total;
        *(int*)(header + 12) = grassRes;
        *(float*)(header + 16) = grassOrigin;
        *(float*)(header + 20) = grassTexel;
        *(int*)(header + 24) = TYPE_COUNT;
        *(int*)(header + 28) = 1;   // one mask block (grass); land cover is derived at runtime
        std::fwrite(header, 1, 32, fp);
        for (int t = 0; t < TYPE_COUNT; ++t)
            for (size_t i = 0; i < recs[t].size(); ++i)
            {
                const Rec& r = recs[t][i];
                int type = t;
                // Undo the loader's frame change so the file stays in reference coordinates.
                float f[10] = { float(-r.x), float(r.z), float(r.y), r.s, r.sy,
                                float(-r.yaw), float(-r.la), r.l, r.H, r.seed };
                std::fwrite(&type, 4, 1, fp);
                std::fwrite(f, sizeof(float), 10, fp);
            }
        if (!grass.empty()) std::fwrite(grass.data(), 1, grass.size(), fp);
        std::fclose(fp);
        return true;
    }
// Bilinear sample of one channel of a mask block, 0..1.
static float sampleMask(const std::vector<unsigned char>& src, int channel, float x, float y)
{
    if (grassRes <= 0 || src.empty()) return 0.0f;
    float fx = (x - grassOrigin) / grassTexel - 0.5f;
    float fy = (y - grassOrigin) / grassTexel - 0.5f;
    if (fx < 0.0f || fy < 0.0f || fx >= grassRes - 1 || fy >= grassRes - 1) return 0.0f;
    int i = (int)fx, j = (int)fy;
    float tx = fx - i, ty = fy - j;
    const unsigned char* d = src.data();
    const size_t stride = (size_t)grassRes * 4;
    const unsigned char* r0 = d + j * stride + i * 4;
    const unsigned char* r1 = r0 + stride;
    float a = r0[channel] * (1.0f - tx) + r0[4 + channel] * tx;
    float b = r1[channel] * (1.0f - tx) + r1[4 + channel] * tx;
    return (a * (1.0f - ty) + b * ty) / 255.0f;
}

// Ground flora: 0 dune grass, 1 tall meadow grass, 2 sea oats, 3 beach creeper.
// The masks are stored in reference coordinates (the same bake as the plants), so the lookup
// mirrors x the same way the records above are mirrored.
static float flora(int channel, float x, float y)
{
    return sampleMask(grass, channel, twWorldX(x), y);
}

// Land cover, mirroring the reference terrain shader's own classification:
// 0 forest weight, 1 bare rock, 2 sand, 3 path.
static float cover(int channel, float x, float y)
{
    return sampleMask(land, channel, twWorldX(x), y);
}

} // namespace twVegData

// ---------------------------------------------------------------- crown coverage raster
// A coarse "is this ground under a crown" mask, stamped from the tree and shrub records. The
// terrain shader has no idea what is standing on it, so without this the gaps between crowns show
// the same olive scrub as an open meadow 200 m away, and a closed rainforest reads as pockmarked
// hillside. The reference gets the same information from the forest weight in its terrain shader.
namespace twGround
{
static const int RES = 512;
static const float EXTENT = 1024.0f;      // half extent, metres
static std::vector<unsigned char> cover;

static inline int indexOf(int i, int j) { return j * RES + i; }

static void build()
{
    cover.assign((size_t)RES * RES, 0);
    const float texel = 2.0f * EXTENT / RES;
    for (int t = 0; t < 2; ++t)
    {
        const std::vector<twVegData::Rec>& list =
            twVegData::recs[t == 0 ? twVegData::TREE : twVegData::SHRUB];
        for (size_t n = 0; n < list.size(); ++n)
        {
            const twVegData::Rec& r = list[n];
            const float H = std::max(1.0f, r.H);
            const float R = (t == 0) ? H * 0.42f * std::max(0.7f, r.s) : H * 0.72f;
            const int peak = (t == 0) ? 235 : 110;
            int i0 = (int)std::floor((r.x - R + EXTENT) / texel);
            int i1 = (int)std::ceil((r.x + R + EXTENT) / texel);
            int j0 = (int)std::floor((r.y - R + EXTENT) / texel);
            int j1 = (int)std::ceil((r.y + R + EXTENT) / texel);
            if (i1 < 0 || j1 < 0 || i0 >= RES || j0 >= RES) continue;
            i0 = std::max(0, i0); j0 = std::max(0, j0);
            i1 = std::min(RES - 1, i1); j1 = std::min(RES - 1, j1);
            for (int j = j0; j <= j1; ++j)
            {
                float py = -EXTENT + (j + 0.5f) * texel;
                for (int i = i0; i <= i1; ++i)
                {
                    float px = -EXTENT + (i + 0.5f) * texel;
                    float dx = px - r.x, dy = py - r.y;
                    float d = std::sqrt(dx * dx + dy * dy) / R;
                    if (d >= 1.0f) continue;
                    float k = 1.0f - d * d;
                    int v = (int)(peak * k);
                    unsigned char& dst = cover[indexOf(i, j)];
                    if (v > dst) dst = (unsigned char)v;
                }
            }
        }
    }
    long nz = 0;
    for (size_t i = 0; i < cover.size(); ++i) if (cover[i] > 0) ++nz;
    OSG_NOTICE << "[Tidewater] crown coverage: " << (100.0 * nz / cover.size()) << "% of the island"
               << std::endl;
}

// Bilinear 0..1
static float at(float x, float y)
{
    if (cover.empty()) return 0.0f;
    const float texel = 2.0f * EXTENT / RES;
    float fx = (x + EXTENT) / texel - 0.5f, fy = (y + EXTENT) / texel - 0.5f;
    if (fx < 0.0f || fy < 0.0f || fx >= RES - 1 || fy >= RES - 1) return 0.0f;
    int i = (int)fx, j = (int)fy;
    float tx = fx - i, ty = fy - j;
    float a = cover[indexOf(i, j)] * (1.0f - tx) + cover[indexOf(i + 1, j)] * tx;
    float b = cover[indexOf(i, j + 1)] * (1.0f - tx) + cover[indexOf(i + 1, j + 1)] * tx;
    return (a * (1.0f - ty) + b * ty) / 255.0f;
}

} // namespace twGround

#endif
