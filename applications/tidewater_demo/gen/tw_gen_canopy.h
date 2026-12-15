// tw_gen_canopy.h
// Faithful C++17 port of Tidewater's broadleaf canopy bake (the reference's runtime startup bake):
//   reference/src/world/vegetation/PlantGeometry.js -- buildTreeNear / buildShrubNear / lobed crown
//                                                     geometry / LOBE_TABLE (tree and shrub crowns)
//   reference/src/world/vegetation/Impostors.js    -- octahedral impostor atlas: hemi-oct frame
//                                                     directions (OCT_N = 6), per-frame orthographic
//                                                     matrices, atlas layout
//   reference/src/world/vegetation/VegMaterials.js -- createCanopyBakeMaterials (the two unlit atlas
//                                                     materials), canopyModule colour/leaf helpers
//   reference/src/world/vegetation/LeafTextures.js -- the leaf-cluster atlas (tw_gen_leaf.h)
//   reference/src/world/vegetation/VegNodes.js    -- vegHash12 / vegNoise
//   reference/src/world/vegetation/Vegetation.js  -- axisSphere + variant/group assembly
//
// API:
//   twGen::CanopyResult generateCanopy( int seed = 7, const char* dumpDir = 0 );
//
// The products are byte-for-byte the two formats canopy.inc loads:
//   nearBin : "TWCANOPY" + version 1 + count + octN + framePx + treeAxis[4] + shrubAxis[4],
//             then per variant shrub/nv/ni + nv * 16 floats (pos3 nor3 uv2 aVeg4 aMat4) + ni uint32;
//   impA/B  : variantCount * OCT_N * FRAME_PX wide, OCT_N * FRAME_PX high, RGBA8.
//             A = (leaf brightness / 1.4 | bark brightness, leaf flag, card colour random, 1)
//             B = (plant-local normal * 0.5 + 0.5, crown exposure)
// The reference renders the atlas on the GPU with a 128 px frame per direction and a mipmapped leaf
// texture. This port rasterizes on the CPU with the same frame matrices, the same 1-sample pixel
// centres, the same depth test, the same fixed leaf alpha cut and a box-filtered leaf mip chain with
// trilinear sampling (the GPU's automatic LOD, isotropic). Antialiasing is therefore identical to a
// 1-sample render target, and the mip filter reproduces the reference's minified alpha coverage.
//
// Byte order: little-endian, the reference bake's own layout (memcpy of native x86 values).
//
// The reference geometry has fixed internal seeds (tree 21, shrub 31, LOBE_TABLE 4711) and the tree
// and shrub crown variants are global constants, so `seed` is accepted for API symmetry with the
// other generators (same island seed) but cannot change the canopy: the reference bake has no
// seed-dependent canopy either.

#ifndef TW_GEN_CANOPY_H
#define TW_GEN_CANOPY_H

#include "tw_gen_math.h"
#include "tw_gen_leaf.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace twGen
{
namespace canopy
{
    // ================================================================== constants (Impostors.js)
    constexpr int OCT_N = 6;          // frames per side
    // Wave 14 (forest5) A/B: 256 px frames were tried and reverted. The reference bakes 128 px and
    // the runtime mip/alpha-coverage path is calibrated to it: at 256 the same leaf mips arrive
    // less minified, so the crowns gain coverage and high-frequency detail the reference does not
    // have, and every forest view got worse (village 31.03/0.4689 -> 31.45/0.4630, aerial
    // 26.97/0.4299 -> 27.25/0.4221, palms 31.83/0.6529 -> 31.91/0.6504; only tLowSun RMSE
    // improved 27.71->27.39 while SSIM fell 0.5540->0.5469). Sharpness is not the fidelity gap;
    // forest tone/coverage is. Kept 128 exactly as the reference.
    constexpr int FRAME_PX = 128;     // pixel size of one frame
    constexpr int TREE_SEED = 21;     // PlantGeometry.buildTreeNear default
    constexpr int SHRUB_SEED = 31;    // PlantGeometry.buildShrubNear default
    constexpr int LEAF_SIZE = 1024;   // LeafTextures.js SIZE
    constexpr double F64 = 6.283;     // the card yaw turn constant PlantGeometry.js writes (not 2*PI!)

    // ================================================================== small vector helpers
    struct V3
    {
        double x, y, z;
        V3() : x(0), y(0), z(0) {}
        V3(double X, double Y, double Z) : x(X), y(Y), z(Z) {}
    };

    inline V3 vadd(const V3& a, const V3& b) { return V3(a.x + b.x, a.y + b.y, a.z + b.z); }
    inline V3 vsub(const V3& a, const V3& b) { return V3(a.x - b.x, a.y - b.y, a.z - b.z); }
    inline V3 vmul(const V3& a, double s) { return V3(a.x * s, a.y * s, a.z * s); }
    inline V3 vmulv(const V3& a, const V3& b) { return V3(a.x * b.x, a.y * b.y, a.z * b.z); }
    inline V3 vdivv(const V3& a, const V3& b) { return V3(a.x / b.x, a.y / b.y, a.z / b.z); }
    inline double vdot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline V3 vcross(const V3& a, const V3& b)
    {
        return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }
    inline double vlen2(const V3& a) { return a.x * a.x + a.y * a.y + a.z * a.z; }
    // three.js Vector3.length() uses Math.hypot; std::hypot is the same robust 3-argument form.
    inline double vlen(const V3& a) { return std::hypot(a.x, a.y, a.z); }
    inline V3 vnorm(const V3& a)
    {
        const double l = vlen(a);
        const double d = (l != 0.0) ? l : 1.0;   // Vector3.normalize(): divideScalar( length() || 1 )
        return V3(a.x / d, a.y / d, a.z / d);
    }
    inline V3 vlerp(const V3& a, const V3& b, double t) { return V3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t); }
    inline V3 vaddScaled(const V3& a, const V3& b, double s) { return V3(a.x + b.x * s, a.y + b.y * s, a.z + b.z * s); }
    inline double jsHypot2(double x, double z) { return std::hypot(x, z); }
    inline double smoothD(double a, double b, double x) { return smoothstep(a, b, x); }

    const V3 UP(0.0, 1.0, 0.0);

    // ================================================================== GeoBuilder (GeoBuilder.js)
    // Every attribute is stored as float: the reference GeoBuilder writes one Float32Array, and all
    // later stages (lobe variants, the bake, the .bin) read those narrowed values back.
    struct Geo
    {
        std::vector<float> pos, nor, uv, veg, mat, lobe;   // lobe.w = lobe id, -1 = no lobe
        std::vector<uint32_t> idx;
        int count() const { return (int)(pos.size() / 3); }
        int triangles() const { return (int)(idx.size() / 3); }
    };

    namespace detail
    {
        inline int vertexOf(Geo& g, const V3& p, const V3& n, double u, double v,
                            const double veg4[4], const double mat4[4], const double lobe4[4], int kind)
        {
            g.pos.push_back((float)p.x); g.pos.push_back((float)p.y); g.pos.push_back((float)p.z);
            g.nor.push_back((float)n.x); g.nor.push_back((float)n.y); g.nor.push_back((float)n.z);
            g.uv.push_back((float)u); g.uv.push_back((float)v);
            for (int i = 0; i < 4; ++i) g.veg.push_back((float)veg4[i]);
            for (int i = 0; i < 4; ++i) g.mat.push_back((float)mat4[i]);
            if (lobe4) { for (int i = 0; i < 4; ++i) g.lobe.push_back((float)lobe4[i]); }
            else { g.lobe.push_back(0.0f); g.lobe.push_back(0.0f); g.lobe.push_back(0.0f); g.lobe.push_back((float)(-1 - kind)); }
            return g.count() - 1;
        }
        inline V3 posAt(const Geo& g, int i) { return V3(g.pos[i * 3], g.pos[i * 3 + 1], g.pos[i * 3 + 2]); }
    }
    using detail::vertexOf;

    inline void tri(Geo& g, int a, int b, int c) { g.idx.push_back((uint32_t)a); g.idx.push_back((uint32_t)b); g.idx.push_back((uint32_t)c); }
    inline void quad(Geo& g, int a, int b, int c, int d) { tri(g, a, b, c); tri(g, a, c, d); }

    // ================================================================== PlantGeometry.js
    constexpr double TREE_H = 12.5;
    const double TREE_LOBES[8][4] = {
        { 0.4, 9.9, -0.3, 2.9 }, { -2.0, 8.3, 1.6, 2.6 }, { 3.0, 7.7, 1.2, 2.4 },
        { 1.7, 6.8, -3.0, 2.5 }, { -3.2, 6.3, -1.8, 2.3 }, { 0.4, 5.6, 3.4, 2.2 },
        { -1.1, 11.2, -1.7, 1.8 }, { 3.7, 5.2, -0.9, 1.9 }
    };
    const double TREE_FORK[3] = { 0.15, 3.7, -0.05 };
    constexpr double SHRUB_H = 1.6;
    const double SHRUB_LOBES[5][4] = {
        { 0.0, 0.85, 0.0, 0.8 }, { 0.75, 0.6, 0.35, 0.6 }, { -0.6, 0.55, 0.55, 0.6 },
        { -0.25, 0.65, -0.75, 0.62 }, { 0.35, 1.25, -0.25, 0.48 }
    };
    constexpr int TREE_VARIANTS = 3;
    constexpr int SHRUB_VARIANTS = 2;

    // Per-variant lobe scales (0 = dropped), generated once with mulberry32(4711) exactly as
    // PlantGeometry.LOBE_TABLE does: trees 3 variants x 8 lobes, then shrubs 2 variants x 8 lobes.
    inline void buildLobeTable(float* t, int* droppedOut = 0)
    {
        Mulberry32 rand(4711u);
        int droppedTotal = 0;
        for (int v = 0; v < TREE_VARIANTS + SHRUB_VARIANTS; ++v)
        {
            const bool shrub = v >= TREE_VARIANTS;
            const int n = shrub ? 5 : 8;
            int dropped = 0;
            for (int k = 0; k < 8; ++k)
            {
                if (k >= n) continue;
                const bool drop = (k >= 2) && (rand.next() < 0.3) && (dropped < (shrub ? 1 : 3));
                if (drop) ++dropped;
                t[v * 8 + k] = drop ? 0.0f : (float)(0.74 + 0.44 * rand.next());
            }
            droppedTotal += dropped;
        }
        if (droppedOut) *droppedOut = droppedTotal;
    }

    // addBranch: a straight tapered tube (rotation frame from the direction, three.js style).
    // radiusFn is optional: trunkR in buildTreeNear.
    template <typename FlexFn>
    inline void addBranch(Geo& b, const V3& p0, const V3& p1, double r0, double r1, int radial, int rows,
                          const double mat4[4], double hScale, FlexFn flex, const std::function<double(double, double, const V3&)>* radiusFn)
    {
        const V3 dirV = vsub(p1, p0);
        const double len = vlen(dirV);
        const V3 dir = vnorm(dirV);
        const V3 tmp = (std::fabs(dir.y) < 0.9) ? UP : V3(1, 0, 0);
        const V3 X = vnorm(vcross(dir, tmp));
        const V3 Z = vnorm(vcross(X, dir));
        const int start = b.count();
        for (int j = 0; j <= rows; ++j)
        {
            const double f = (double)j / (double)rows;
            const V3 c = vaddScaled(p0, dir, len * f);
            for (int i = 0; i <= radial; ++i)
            {
                const double a = ((double)i / (double)radial) * PI * 2.0;
                const double r = radiusFn ? (*radiusFn)(f, a, c) : (r0 + (r1 - r0) * f);
                const V3 n = vadd(vmul(X, std::cos(a)), vmul(Z, std::sin(a)));
                const V3 p = vaddScaled(c, n, r);
                const double veg4[4] = { std::max(0.0, p.y / hScale), flex(p), 0.0, 0.0 };
                vertexOf(b, p, n, (double)i / (double)radial, f * len, veg4, mat4, 0, 0);
            }
        }
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < radial; ++i)
            {
                const int a = start + j * (radial + 1) + i;
                const int c = a + radial + 1;
                quad(b, a, c, c + 1, a + 1);
            }
    }

    // addLimb: a tapered tube along a quadratic Bezier (rotation-minimising frame).
    template <typename FlexFn>
    inline void addLimb(Geo& b, const V3& p0, const V3& ctrl, const V3& p1, double r0, double r1,
                       int radial, int rows, const double mat4[4], double hScale, FlexFn flex)
    {
        const int start = b.count();
        auto pt = [&](double t) {
            return vadd(vadd(vmul(p0, (1.0 - t) * (1.0 - t)), vmul(ctrl, 2.0 * (1.0 - t) * t)), vmul(p1, t * t));
        };
        auto tan = [&](double t) {
            return vnorm(vadd(vmul(vsub(ctrl, p0), 2.0 * (1.0 - t)), vmul(vsub(p1, ctrl), 2.0 * t)));
        };
        V3 T = tan(0.0);
        const V3 tmp = (std::fabs(T.y) < 0.9) ? UP : V3(1, 0, 0);
        V3 X = vnorm(vcross(T, tmp));
        double len = 0.0;
        V3 prev = pt(0.0);
        for (int j = 0; j <= rows; ++j)
        {
            const double f = (double)j / (double)rows;
            const V3 c = pt(f);
            len += vlen(vsub(c, prev));
            prev = c;
            const V3 Tn = tan(f);
            X = vnorm(vaddScaled(X, Tn, -vdot(X, Tn)));
            T = Tn;
            const V3 Z = vnorm(vcross(X, T));
            const double r = r0 + (r1 - r0) * std::pow(f, 0.8);
            for (int i = 0; i <= radial; ++i)
            {
                const double a = ((double)i / (double)radial) * PI * 2.0;
                const V3 n = vadd(vmul(X, std::cos(a)), vmul(Z, std::sin(a)));
                const V3 p = vaddScaled(c, n, r);
                const double veg4[4] = { std::max(0.0, p.y / hScale), flex(p), 0.0, 0.0 };
                vertexOf(b, p, n, (double)i / (double)radial, len, veg4, mat4, 0, 0);
            }
        }
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < radial; ++i)
            {
                const int a = start + j * (radial + 1) + i;
                const int c = a + radial + 1;
                quad(b, a, c, c + 1, a + 1);
            }
    }

    // Leaf-cluster card spec (created by clumpCards / lobeCards, emitted later by emitCards).
    struct CardSpec
    {
        V3 center;
        double size;
        V3 normal;
        double yaw;
        V3 lobeC;
        double lobeR;
        int lobeId;
        V3 crownC, crownR;
        double hScale;
        int part;
        bool hasClump;
        V3 clumpC;
        double clumpR;
    };

    // addCard: a quad facing `normal`, rotated by `yaw` around it. Vertex normals blend the lobe
    // sphere and the whole crown; aMat.y = exposure (0 inner .. 1 outer).
    template <typename FlexFn>
    inline void addCard(Geo& b, const CardSpec& s, Mulberry32& rand, FlexFn flex)
    {
        const V3 n = vnorm(s.normal);
        const V3 tmp = (std::fabs(n.y) < 0.95) ? UP : V3(1, 0, 0);
        const V3 X = vnorm(vcross(tmp, n));
        const V3 Y = vnorm(vcross(n, X));
        const double cy = std::cos(s.yaw), sy = std::sin(s.yaw);
        const V3 Xr = vadd(vmul(X, cy), vmul(Y, sy));
        const V3 Yr = vadd(vmul(Y, cy), vmul(X, -sy));
        const double cr = rand.next();
        const double card = rand.next();
        const double ph = rand.next();
        int ids[4] = { 0, 0, 0, 0 };
        static const double corners[4][4] = {
            { -0.5, -0.5, 0.0, 0.0 }, { 0.5, -0.5, 1.0, 0.0 }, { 0.5, 0.5, 1.0, 1.0 }, { -0.5, 0.5, 0.0, 1.0 }
        };
        for (int ci = 0; ci < 4; ++ci)
        {
            const double x = corners[ci][0], y = corners[ci][1], u = corners[ci][2], v = corners[ci][3];
            const V3 p = vaddScaled(vaddScaled(s.center, Xr, x * s.size), Yr, y * s.size);
            const V3 dlRaw = s.hasClump ? vsub(p, s.clumpC) : vsub(p, s.lobeC);
            const double dlDiv = s.hasClump ? s.clumpR : s.lobeR;
            const V3 dl(dlRaw.x / dlDiv, dlRaw.y / dlDiv, dlRaw.z / dlDiv);
            const V3 dc = vdivv(vsub(p, s.crownC), s.crownR);
            const V3 nn = vnorm(vadd(vadd(vmul(vnorm(dl), 0.5), vmul(vnorm(dc), 0.4)), vmul(n, 0.2)));
            const double ext = std::min(1.0, 0.5 * std::min(1.0, vlen(dl)) + 0.4 * std::min(1.0, vlen(dc))
                                            + 0.25 * std::max(0.0, dc.y));
            const double hf = std::max(0.0, p.y / s.hScale);
            const double veg4[4] = { hf, flex(p), 1.0, ph };
            const double mat4[4] = { (double)s.part, 0.2 + 0.8 * ext * ext, cr, card };
            const double lobe4[4] = { s.lobeC.x - p.x, s.lobeC.y - p.y, s.lobeC.z - p.z, (double)s.lobeId };
            ids[ci] = vertexOf(b, p, nn, u, v, veg4, mat4, lobe4, 0);
        }
        quad(b, ids[0], ids[1], ids[2], ids[3]);
    }

    // fills a lobe with leaf cards, biased towards its shell (the lobe reads as a volume, with gaps)
    inline void lobeCards(std::vector<CardSpec>& cards, const double L[4], int id, int count, double size,
                          const V3& crownC, const V3& crownR, Mulberry32& rand, double hScale, int part,
                          double flatten)
    {
        const V3 lobeC(L[0], L[1], L[2]);
        const double R = L[3];
        for (int k = 0; k < count; ++k)
        {
            double x, y, z;
            do
            {
                x = rand.next() * 2.0 - 1.0; y = rand.next() * 2.0 - 1.0; z = rand.next() * 2.0 - 1.0;
            } while (x * x + y * y + z * z > 1.0 || y < -0.75);
            const double l = std::hypot(x, y, z);
            const double shell = 0.45 + 0.55 * std::sqrt(l);
            const V3 c = vadd(V3(x / l * shell * R * 0.85, y / l * shell * R * 0.85 * flatten, z / l * shell * R * 0.85), lobeC);
            const V3 out = vnorm(vsub(c, lobeC));
            const V3 normal = vnorm(vlerp(out, UP, 0.35 + rand.next() * 0.35));
            CardSpec s;
            s.center = c;
            s.size = size * (0.8 + rand.next() * 0.45);
            s.normal = normal;
            s.yaw = rand.next() * F64;
            s.lobeC = lobeC; s.lobeR = R; s.lobeId = id; s.crownC = crownC; s.crownR = crownR;
            s.hScale = hScale; s.part = part; s.hasClump = false;
            cards.push_back(s);
        }
    }

    // Leaf clumps at the branch tips of a lobe: each clump is a few crossing cards around its centre;
    // returns the clump tips (used for the twigs of the two lobes no variant drops).
    inline void clumpCards(std::vector<CardSpec>& cards, std::vector<V3>& tips, const double L[4], int id,
                           int clumps, double clumpR, int cardsPer, double size, const V3& crownC,
                           const V3& crownR, Mulberry32& rand, double hScale, int part, double flatten)
    {
        const V3 lobeC(L[0], L[1], L[2]);
        const double R = L[3];
        for (int k = 0; k < clumps; ++k)
        {
            double x, y, z;
            do
            {
                x = rand.next() * 2.0 - 1.0; y = rand.next() * 2.0 - 1.0; z = rand.next() * 2.0 - 1.0;
            } while (x * x + y * y + z * z > 1.0 || y < -0.55);
            const double l = std::hypot(x, y, z);
            const double reach = 0.3 + 0.7 * std::sqrt(rand.next());
            const V3 c = vadd(vmul(V3(x / l, y / l * flatten, z / l), reach * R * 0.85), lobeC);
            const double rc = clumpR * (0.65 + rand.next() * 0.7);
            tips.push_back(c);
            const V3 out = vnorm(vsub(c, lobeC));
            for (int j = 0; j < cardsPer; ++j)
            {
                const double rDx = rand.next(), rDy = rand.next(), rDz = rand.next();
                const V3 dir = vnorm(vaddScaled(vaddScaled(vnorm(V3(rDx * 2.0 - 1.0, rDy * 2.0 - 1.0,
                                                                   rDz * 2.0 - 1.0)), out, 0.9), UP, 0.55));
                const double rReach = rand.next();
                const double rCx = rand.next(), rCy = rand.next(), rCz = rand.next();
                const V3 center = vadd(vaddScaled(c, dir, rc * (0.1 + 0.3 * rReach)),
                                      vmul(V3(rCx - 0.5, (rCy - 0.5) * 0.6, rCz - 0.5), rc * 0.5));
                CardSpec s;
                s.center = center;
                s.size = size * rc / clumpR * (0.8 + rand.next() * 0.4);
                s.normal = dir;
                s.yaw = rand.next() * F64;
                s.lobeC = lobeC; s.lobeR = R; s.lobeId = id; s.crownC = crownC; s.crownR = crownR;
                s.hScale = hScale; s.part = part; s.hasClump = true; s.clumpC = c; s.clumpR = rc;
                cards.push_back(s);
            }
        }
    }

    inline bool cardFar(const CardSpec& a, const CardSpec& b)
    {
        return vlen2(vsub(a.center, a.crownC)) > vlen2(vsub(b.center, b.crownC));
    }

    template <typename FlexFn>
    inline void emitCards(Geo& b, std::vector<CardSpec>& cards, const V3& crownC, Mulberry32& rand, FlexFn flex)
    {
        // outermost cards first: early depth test (JS Array.sort is stable; std::stable_sort matches)
        std::stable_sort(cards.begin(), cards.end(), cardFar);
        for (size_t i = 0; i < cards.size(); ++i) addCard(b, cards[i], rand, flex);
    }

    // Broadleaf rainforest tree: buttressed trunk forking into limbs that end in leafy lobes.
    inline Geo buildTreeNear(int seed = TREE_SEED)
    {
        Mulberry32 rand((uint32_t)seed);
        Geo b;
        const double H = TREE_H;
        const V3 crownC(0, 7.8, 0);
        const V3 crownR(5.2, 3.7, 5.2);
        auto flex = [](const V3& p) {
            return std::min(1.0, jsHypot2(p.x, p.z) / 5.0) * smoothD(3.2, 6.5, p.y);
        };
        const V3 fork(TREE_FORK[0], TREE_FORK[1], TREE_FORK[2]);
        std::function<double(double, double, const V3&)> trunkR = [](double f, double a, const V3& c) {
            const double y = c.y;
            const double r = 0.34 - 0.1 * f;
            const double fin = std::pow(std::max(0.0, std::cos(4.0 * a + 0.4)), 4.0)
                             * std::exp(-std::max(y, 0.0) / 0.8);
            return r * (1.0 + 0.9 * fin + 0.25 * std::exp(-std::max(y + 0.3, 0.0) / 0.5));
        };
        const double mat0000[4] = { 0, 0, 0, 0 };
        addBranch(b, V3(0, -0.5, 0), fork, 0.34, 0.24, 10, 7, mat0000, H, flex, &trunkR);

        std::vector<V3> mids;
        for (int li = 0; li < 8; ++li)
        {
            const V3 lc(TREE_LOBES[li][0], TREE_LOBES[li][1], TREE_LOBES[li][2]);
            V3 horiz = vsub(lc, crownC); horiz.y = 0.0; horiz = vnorm(horiz);
            V3 end = vaddScaled(lc, horiz, -TREE_LOBES[li][3] * 0.2);
            end.y = TREE_LOBES[li][1] - TREE_LOBES[li][3] * 0.25;
            auto bow = [&](const V3& a, const V3& e, double k) {
                V3 mid = vlerp(a, e, 0.5);
                const V3 d = vsub(e, a);
                const V3 h(d.x, 0.0, d.z);
                const double rBx = rand.next(), rBy = rand.next(), rBz = rand.next();
                const V3 jit((rBx - 0.5) * 0.5, (rBy - 0.5) * 0.3, (rBz - 0.5) * 0.5);
                mid = vaddScaled(mid, h, -0.28 * k);
                mid = vadd(mid, V3(0.0, vlen(d) * 0.16 * k, 0.0));
                mid = vadd(mid, vmul(jit, vlen(d) * 0.25));
                return mid;
            };
            if (li < 5)
            {
                // hoisted: C++ argument evaluation order is unspecified, the JS constructor order is x, y, z
                const double rSx = rand.next(), rSy = rand.next(), rSz = rand.next();
                const V3 start = vadd(fork, V3((rSx - 0.5) * 0.2, -0.2 - rSy * 0.3, (rSz - 0.5) * 0.2));
                const V3 ctrl = bow(start, end, 1.0);
                addLimb(b, start, ctrl, end, 0.18, 0.05, 6, 5, mat0000, H, flex);
                mids.push_back(vadd(vadd(vmul(start, 0.25), vmul(ctrl, 0.5)), vmul(end, 0.25)));
            }
            else
            {
                V3 best = mids[0];
                for (size_t m = 0; m < mids.size(); ++m)
                    if (vlen(vsub(mids[m], lc)) < vlen(vsub(best, lc))) best = mids[m];
                addLimb(b, best, bow(best, end, 0.6), end, 0.085, 0.03, 4, 3, mat0000, H, flex);
            }
        }

        std::vector<CardSpec> cards;
        for (int li = 0; li < 8; ++li)
        {
            std::vector<V3> tips;
            clumpCards(cards, tips, TREE_LOBES[li], li, (int)jsRound(3.9 * TREE_LOBES[li][3]), 0.82, 3, 1.45,
                       crownC, crownR, rand, H, 1, 0.72);
            const V3 base(TREE_LOBES[li][0], TREE_LOBES[li][1] - TREE_LOBES[li][3] * 0.3, TREE_LOBES[li][2]);
            if (li < 2)
            {
                for (size_t ti = 0; ti < tips.size(); ++ti)
                {
                    const double tLerp = 0.4 + rand.next() * 0.25;
                    const double rTx = rand.next(), rTy = rand.next(), rTz = rand.next();
                    const V3 from = vadd(vlerp(base, tips[ti], tLerp),
                                         vmul(V3(rTx - 0.5, (rTy - 0.5) * 0.4, rTz - 0.5), 0.5));
                    addBranch(b, from, vlerp(from, tips[ti], 0.7), 0.035, 0.014, 3, 1, mat0000, H, flex, 0);
                }
            }
        }
        emitCards(b, cards, crownC, rand, flex);
        return b;
    }

    // Shrub: a few leafy lobes on short stems (stems are part 5: bark of a shrub).
    inline Geo buildShrubNear(int seed = SHRUB_SEED)
    {
        Mulberry32 rand((uint32_t)seed);
        Geo b;
        const V3 crownC(0, 0.7, 0);
        const V3 crownR(1.1, 0.75, 1.1);
        auto flex = [](const V3& p) { return std::min(1.0, p.y / 1.3); };
        const double mat5000[4] = { 5, 0, 0, 0 };
        for (int i = 0; i < 3; ++i)
        {
            const double* L = SHRUB_LOBES[i + 1];
            addBranch(b, V3(0, -0.1, 0), V3(L[0] * 0.6, L[1] * 0.7, L[2] * 0.6), 0.035, 0.015, 3, 1,
                      mat5000, SHRUB_H, flex, 0);
        }
        std::vector<CardSpec> cards;
        for (int li = 0; li < 5; ++li)
            lobeCards(cards, SHRUB_LOBES[li], li, (int)jsRound(15.0 * SHRUB_LOBES[li][3]), 0.85,
                      crownC, crownR, rand, SHRUB_H, 4, 0.8);
        emitCards(b, cards, crownC, rand, flex);
        return b;
    }

    // Copy of a lobed geometry with the lobe scales of one variant applied on the CPU (for the bake):
    // positions move towards their lobe centre by (1 - scale); a dropped lobe (scale 0) collapses.
    inline Geo lobeVariantGeometry(const Geo& src, const float* table, int offset)
    {
        Geo g;
        g.pos = src.pos; g.nor = src.nor; g.uv = src.uv; g.veg = src.veg; g.mat = src.mat; g.lobe = src.lobe;
        g.idx = src.idx;
        const int n = g.count();
        for (int i = 0; i < n; ++i)
        {
            const double id = g.lobe[(size_t)i * 4 + 3];
            if (id < 0.0) continue;
            const double k = 1.0 - (double)table[offset + (int)id];
            for (int c = 0; c < 3; ++c)
                 g.pos[(size_t)i * 3 + c] = (float)((double)src.pos[(size_t)i * 3 + c]
                                                   + (double)src.lobe[(size_t)i * 4 + c] * k);
        }
        return g;
    }

    // Vegetation.js axisSphere(): crown centre on the plant axis, frame radius, quad extents
    struct Axis
    {
        double centerY, radius, rh, hv;
    };
    inline Axis axisSphere(const Geo& g)
    {
        const int n = g.count();
        double y0 = std::numeric_limits<double>::infinity(), y1 = -y0;
        for (int i = 0; i < n; ++i)
        {
            const double y = (double)g.pos[(size_t)i * 3 + 1];
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        const double cy = (y0 + y1) * 0.5;
        double r = 0.0, rh = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double dx = (double)g.pos[(size_t)i * 3];
            const double dy = (double)g.pos[(size_t)i * 3 + 1] - cy;
            const double dz = (double)g.pos[(size_t)i * 3 + 2];
            const double d = std::hypot(dx, dy, dz);
            if (d > r) r = d;
            const double h = std::hypot(dx, dz);
            if (h > rh) rh = h;
        }
        Axis a;
        a.centerY = cy; a.radius = r * 1.02; a.rh = rh * 1.03; a.hv = (y1 - y0) * 0.5 * 1.03;
        return a;
    }

    // ================================================================== TWCANOPY writer
    inline void putI32(std::vector<unsigned char>& v, int32_t x)
    {
        unsigned char b[4]; std::memcpy(b, &x, 4); v.insert(v.end(), b, b + 4);
    }
    inline void putU32(std::vector<unsigned char>& v, uint32_t x)
    {
        unsigned char b[4]; std::memcpy(b, &x, 4); v.insert(v.end(), b, b + 4);
    }
    inline void putF32(std::vector<unsigned char>& v, float x)
    {
        unsigned char b[4]; std::memcpy(b, &x, 4); v.insert(v.end(), b, b + 4);
    }

    struct NearVariant
    {
        int shrub;
        const Geo* geo;
    };

    // nearBin: "TWCANOPY" header + the 16 floats/vertex the port's near shader consumes.
    inline std::vector<unsigned char> buildNearBin(const std::vector<NearVariant>& variants,
                                                   const Axis& treeAxis, const Axis& shrubAxis)
    {
        std::vector<unsigned char> out;
        out.reserve(4096);
        const char magic[8] = { 'T', 'W', 'C', 'A', 'N', 'O', 'P', 'Y' };
        out.insert(out.end(), magic, magic + 8);
        putI32(out, 1);
        putI32(out, (int32_t)variants.size());
        putI32(out, OCT_N);
        putI32(out, FRAME_PX);
        putF32(out, (float)treeAxis.centerY); putF32(out, (float)treeAxis.radius);
        putF32(out, (float)treeAxis.rh); putF32(out, (float)treeAxis.hv);
        putF32(out, (float)shrubAxis.centerY); putF32(out, (float)shrubAxis.radius);
        putF32(out, (float)shrubAxis.rh); putF32(out, (float)shrubAxis.hv);
        for (size_t v = 0; v < variants.size(); ++v)
        {
            const Geo& g = *variants[v].geo;
            const int nv = g.count(), ni = (int)g.idx.size();
            putI32(out, variants[v].shrub); putI32(out, nv); putI32(out, ni);
            for (int i = 0; i < nv; ++i)
            {
                for (int c = 0; c < 3; ++c) putF32(out, g.pos[(size_t)i * 3 + c]);
                for (int c = 0; c < 3; ++c) putF32(out, g.nor[(size_t)i * 3 + c]);
                for (int c = 0; c < 2; ++c) putF32(out, g.uv[(size_t)i * 2 + c]);
                for (int c = 0; c < 4; ++c) putF32(out, g.veg[(size_t)i * 4 + c]);
                for (int c = 0; c < 4; ++c) putF32(out, g.mat[(size_t)i * 4 + c]);
            }
            for (int i = 0; i < ni; ++i) putU32(out, g.idx[(size_t)i]);
        }
        return out;
    }

    // ================================================================== octahedral frame matrix (Impostors.js)
    struct Dir { double x, y, z; };
    // hemi-octahedral decode: (u, v) in [-1, 1]^2 -> unit direction with y >= 0
    inline Dir octDecode(double u, double v)
    {
        const double x = (u - v) * 0.5, z = (u + v) * 0.5;
        const double y = 1.0 - std::fabs(x) - std::fabs(z);
        const double l = 1.0 / std::sqrt(x * x + y * y + z * z);
        Dir d; d.x = x * l; d.y = y * l; d.z = z * l;
        return d;
    }
    struct Basis { double rx, ry, rz, ux, uy, uz; };
    inline Basis frameBasis(const Dir& d)
    {
        double rx = d.z, ry = 0.0, rz = -d.x;         // cross( (0,1,0), d )
        if (rx * rx + ry * ry + rz * rz < 1e-8) { rx = 1.0; ry = 0.0; rz = 0.0; }
        const double rl = 1.0 / std::sqrt(rx * rx + ry * ry + rz * rz);
        rx *= rl; ry *= rl; rz *= rl;
        double ux = d.y * rz - d.z * ry;               // cross( d, right )
        double uy = d.z * rx - d.x * rz;
        double uz = d.x * ry - d.y * rx;
        const double ul = 1.0 / std::sqrt(ux * ux + uy * uy + uz * uz);
        Basis b;
        b.rx = rx; b.ry = ry; b.rz = rz; b.ux = ux * ul; b.uy = uy * ul; b.uz = uz * ul;
        return b;
    }

    // ================================================================== leaf atlas mip chain + sampling
    struct Mip { int size; std::vector<unsigned char> data; };
    struct Leaf4 { double cov, bright, cell; };

    // Box-filtered mip chain of the 1024^2 atlas (the reference calls generateMipmaps()); unorm8 in,
    // unorm8 out with round-half-up, exactly like the GPU's 2 x 2 box downsample.
    inline std::vector<Mip> buildLeafMips(const std::vector<unsigned char>& atlas, int size)
    {
        std::vector<Mip> mips;
        Mip m0; m0.size = size; m0.data = atlas;
        mips.push_back(m0);
        int s = size;
        while (s > 1)
        {
            const int ns = s >> 1;
            Mip m; m.size = ns; m.data.assign((size_t)ns * ns * 4, 0);
            const std::vector<unsigned char>& src = mips.back().data;
            for (int y = 0; y < ns; ++y)
                for (int x = 0; x < ns; ++x)
                {
                    const size_t o = ((size_t)y * ns + x) * 4;
                    const size_t a = ((size_t)(2 * y) * s + 2 * x) * 4, b = a + 4;
                    const size_t c = ((size_t)(2 * y + 1) * s + 2 * x) * 4, d = c + 4;
                    for (int k = 0; k < 4; ++k)
                        m.data[o + k] = (unsigned char)std::floor((src[a + k] + src[b + k] + src[c + k]
                                                                  + src[d + k]) * 0.25 + 0.5);
                }
            mips.push_back(m);
            s = ns;
        }
        return mips;
    }

    inline Leaf4 leafFetch(const Mip& level, double u, double v)
    {
        const int size = level.size;
        const unsigned char* data = level.data.data();
        const double fx = u * size - 0.5, fy = v * size - 0.5;
        const double x0 = std::floor(fx), y0 = std::floor(fy);
        const double txf = fx - x0, tyf = fy - y0;
        auto clampi = [&](double q) {
            int i = (int)q;
            return i < 0 ? 0 : (i > size - 1 ? size - 1 : i);
        };
        const int xa = clampi(x0), xb = clampi(x0 + 1.0);
        const int ya = clampi(y0), yb = clampi(y0 + 1.0);
        const size_t i00 = ((size_t)ya * size + xa) * 4, i10 = ((size_t)ya * size + xb) * 4;
        const size_t i01 = ((size_t)yb * size + xa) * 4, i11 = ((size_t)yb * size + xb) * 4;
        const double w00 = (1.0 - txf) * (1.0 - tyf), w10 = txf * (1.0 - tyf);
        const double w01 = (1.0 - txf) * tyf, w11 = txf * tyf;
        Leaf4 o;
        o.cov = (data[i00] * w00 + data[i10] * w10 + data[i01] * w01 + data[i11] * w11) / 255.0;
        o.bright = (data[i00 + 1] * w00 + data[i10 + 1] * w10 + data[i01 + 1] * w01 + data[i11 + 1] * w11) / 255.0;
        o.cell = (data[i00 + 2] * w00 + data[i10 + 2] * w10 + data[i01 + 2] * w01 + data[i11 + 2] * w11) / 255.0;
        return o;
    }

    // vegLeafSample (LeafTextures.js): card uv st, tile 0..3, at the given uv derivatives (per pixel).
    // Tile row = floor(tile/2), tile column = tile & 1, exactly as the port's canopy.frag does.
    // vegLeafSample (LeafTextures.js): card uv st, tile 0..3, at the given uv derivatives (per pixel).
    // Tile row = floor(tile/2), tile column = tile & 1, exactly as the port's canopy.frag does.
    // The reference samples with the 'anisoRepeat' sampler (maxAnisotropy 8); footprint anisotropy up
    // to 8:1 is integrated with a few taps along the major axis at a lower mip (one tap for
    // isotropic footprints, i.e. the plain trilinear case).
    inline Leaf4 leafSample(const std::vector<Mip>& mips, double su, double sv, double tile,
                            double dux, double dvx, double duy, double dvy)
    {
        const int tileRow = (int)std::floor(tile * 0.5);
        const int tileCol = ((int)tile) & 1;
        const double stx = std::min(0.996, std::max(0.004, su));
        const double sty = std::min(0.996, std::max(0.004, sv));
        const double au = (tileCol + stx) * 0.5, av = (tileRow + sty) * 0.5;
        const double W = (double)mips[0].size, scl = 0.5 * W;
        const double fxx = dux * scl, fxy = dvx * scl; // footprint along the pixel's x axis (texels)
        const double fyx = duy * scl, fyy = dvy * scl; // footprint along the pixel's y axis (texels)
        const double rhoX = std::sqrt(fxx * fxx + fxy * fxy);
        const double rhoY = std::sqrt(fyx * fyx + fyy * fyy);
        const double rhoMax = std::max(rhoX, rhoY), rhoMin = std::min(rhoX, rhoY);
        int n = 1;
        const double ratio = rhoMax / std::max(rhoMin, 1e-9);
        while (n < ratio && n < 8) n *= 2;
        const bool alongX = rhoX >= rhoY;
        const double fpx = alongX ? fxx : fyx, fpy = alongX ? fxy : fyy;
        double lod = std::log2(std::max(std::max(rhoMin, rhoMax / n), 1e-6));
        const int last = (int)mips.size() - 1;
        if (!(lod > 0.0)) lod = 0.0;
        if (lod > (double)last) lod = (double)last;
        const int li = (int)std::floor(lod);
        const double lf = lod - (double)li;
        const Mip& level0 = mips[li];
        const bool hasNext = li < last;
        const double mLen = std::max(std::sqrt(fpx * fpx + fpy * fpy), 1e-9);
        const double ux = fpx / mLen, uy = fpy / mLen;
        const double span = rhoMax * 2.0 / W;
        double cov = 0.0, bright = 0.0, cell = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = ((i + 0.5) / (double)n - 0.5) * span;
            const Leaf4 A = leafFetch(level0, au + ux * t, av + uy * t);
            double c0 = A.cov, b0 = A.bright, k0 = A.cell;
            if (hasNext)
            {
                const Leaf4 B = leafFetch(mips[li + 1], au + ux * t, av + uy * t);
                c0 += (B.cov - c0) * lf;
                b0 += (B.bright - b0) * lf;
                k0 += (B.cell - k0) * lf;
            }
            cov += c0; bright += b0; cell += k0;
        }
        const double inv = 1.0 / (double)n;
        Leaf4 o;
        o.cov = cov * inv; o.bright = bright * inv; o.cell = cell * inv;
        return o;
    }

    // ================================================================== vegHash12 / vegNoise (VegNodes.js)
    inline double fractD(double x) { return x - std::floor(x); }
    inline double mixDouble(double a, double b, double t) { return a + (b - a) * t; }
    inline double vegHash12(double px, double py)
    {
        double x = fractD(px * 0.1031), y = fractD(py * 0.1031), z = fractD(px * 0.1031);
        const double d = x * (y + 33.33) + y * (z + 33.33) + z * (x + 33.33);
        x += d; y += d; z += d;
        return fractD((x + y) * z);
    }
    inline double vegNoise(double px, double py)
    {
        const double ix = std::floor(px), iy = std::floor(py);
        const double fx = px - ix, fy = py - iy;
        const double ux = fx * fx * (fx * -2.0 + 3.0), uy = fy * fy * (fy * -2.0 + 3.0);
        const double a = vegHash12(ix, iy), b = vegHash12(ix + 1.0, iy);
        const double c = vegHash12(ix, iy + 1.0), d = vegHash12(ix + 1.0, iy + 1.0);
        return mixDouble(mixDouble(a, b, ux), mixDouble(c, d, ux), uy);
    }
    inline unsigned char q8(double v)
    {
        const double x = v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
        return (unsigned char)std::floor(x * 255.0 + 0.5);
    }

    // ================================================================== atlas bake
    struct Group
    {
        const std::vector<Geo>* variants;
        double centerY, radius, rh, hv;
        int variantBase;
    };

    // The reference renders each atlas with an orthographic camera spanning the whole atlas: one
    // frame cell is 2R world units -> FRAME_PX pixels, and for frame (i, j) of variant vi the
    // plant-local point p projects to
    //   x = right . (p - C) + ((variantBase + vi) * OCT_N + i + 0.5) * 2R
    //   y = up    . (p - C) + (j + 0.5) * 2R
    //   z = d     . (p - C)          (larger = nearer the camera)
    // The port's runtime shader samples v = cv / OCT_N, i.e. raw row 0 = frame row j = 0, so the
    // atlas is written in that order (row 0 = bottom edge of the j = 0 cell).
    struct AtlasImages
    {
        std::vector<unsigned char> A, B;
        int width, height;
    };

    inline AtlasImages bakeAtlases(const Group groups[2], const std::vector<Mip>& leafMips,
                                   int variantCount)
    {
        const int W = variantCount * OCT_N * FRAME_PX;
        const int H = OCT_N * FRAME_PX;
        AtlasImages out;
        out.width = W; out.height = H;
        out.A.assign((size_t)W * H * 4, 0);
        out.B.assign((size_t)W * H * 4, 0);
        std::vector<unsigned char>& A = out.A;
        std::vector<unsigned char>& B = out.B;
        std::vector<double> depth((size_t)FRAME_PX * FRAME_PX);
        const double NEG = -std::numeric_limits<double>::infinity();

        for (int gi = 0; gi < 2; ++gi)
        {
            const Group& g = groups[gi];
            const double R = g.radius;
            const double Cx = 0.0, Cy = g.centerY, Cz = 0.0;
            for (size_t vi = 0; vi < g.variants->size(); ++vi)
            {
                const Geo& geo = (*g.variants)[vi];
                const int nv = geo.count();
                const int nIdx = (int)geo.idx.size();
                std::vector<double> pX(nv), pY(nv), pZ(nv), nX(nv), nY(nv), nZ(nv);
                std::vector<double> uvX(nv), uvY(nv), mt((size_t)nv * 4);
                for (int i = 0; i < nv; ++i)
                {
                    pX[i] = geo.pos[(size_t)i * 3]; pY[i] = geo.pos[(size_t)i * 3 + 1]; pZ[i] = geo.pos[(size_t)i * 3 + 2];
                    nX[i] = geo.nor[(size_t)i * 3]; nY[i] = geo.nor[(size_t)i * 3 + 1]; nZ[i] = geo.nor[(size_t)i * 3 + 2];
                    uvX[i] = geo.uv[(size_t)i * 2]; uvY[i] = geo.uv[(size_t)i * 2 + 1];
                    for (int c = 0; c < 4; ++c) mt[(size_t)i * 4 + c] = geo.mat[(size_t)i * 4 + c];
                }
                const int colBase = (g.variantBase + (int)vi) * OCT_N;
                std::vector<double> sx(nv), sy(nv), sz(nv);
                for (int j = 0; j < OCT_N; ++j)
                {
                    for (int i = 0; i < OCT_N; ++i)
                    {
                        const Dir d = octDecode(-1.0 + 2.0 * i / (OCT_N - 1), -1.0 + 2.0 * j / (OCT_N - 1));
                        const Basis bs = frameBasis(d);
                        const int cellX = (colBase + i) * FRAME_PX, cellY = j * FRAME_PX;
                        const double sc = (double)FRAME_PX / (2.0 * R);
                        for (int k = 0; k < nv; ++k)
                        {
                            const double dx = pX[k] - Cx, dy = pY[k] - Cy, dz = pZ[k] - Cz;
                            const double X = bs.rx * dx + bs.ry * dy + bs.rz * dz;
                            const double Y = bs.ux * dx + bs.uy * dy + bs.uz * dz;
                            const double Z = d.x * dx + d.y * dy + d.z * dz;
                            sx[k] = (X + (colBase + i + 0.5) * 2.0 * R) * sc - (double)cellX;
                            sy[k] = (Y + (j + 0.5) * 2.0 * R) * sc - (double)cellY;
                            sz[k] = Z;
                        }
                        std::fill(depth.begin(), depth.end(), NEG);
                        for (int t = 0; t < nIdx; t += 3)
                        {
                            const int ia = (int)geo.idx[t], ib = (int)geo.idx[t + 1], ic = (int)geo.idx[t + 2];
                            const double ax = sx[ia], ay = sy[ia];
                            const double bx2 = sx[ib], by2 = sy[ib], cx2 = sx[ic], cy2 = sy[ic];
                            double area = (bx2 - ax) * (cy2 - ay) - (cx2 - ax) * (by2 - ay);
                            if (area == 0.0) continue;
                            const double sgn = area > 0.0 ? 1.0 : -1.0;
                            if (sgn < 0.0) area = -area;
                            const double invArea = 1.0 / area;
                            const double invD = sgn * invArea;
                            const double u0 = uvX[ia], u1 = uvX[ib], u2 = uvX[ic];
                            const double v0 = uvY[ia], v1 = uvY[ib], v2 = uvY[ic];
                            const double dux = ((u1 - u0) * (cy2 - ay) - (u2 - u0) * (by2 - ay)) * invD;
                            const double duy = ((u2 - u0) * (bx2 - ax) - (u1 - u0) * (cx2 - ax)) * invD;
                            const double dvx = ((v1 - v0) * (cy2 - ay) - (v2 - v0) * (by2 - ay)) * invD;
                            const double dvy = ((v2 - v0) * (bx2 - ax) - (v1 - v0) * (cx2 - ax)) * invD;
                            const double mnx = std::min(ax, std::min(bx2, cx2));
                            const double mxx = std::max(ax, std::max(bx2, cx2));
                            const double mny = std::min(ay, std::min(by2, cy2));
                            const double mxy = std::max(ay, std::max(by2, cy2));
                            const int px0 = std::max(0, (int)std::floor(mnx));
                            const int px1 = std::min(FRAME_PX - 1, (int)std::ceil(mxx));
                            const int py0 = std::max(0, (int)std::floor(mny));
                            const int py1 = std::min(FRAME_PX - 1, (int)std::ceil(mxy));
                            for (int py = py0; py <= py1; ++py)
                            {
                                const double fy = (double)py + 0.5;
                                for (int px = px0; px <= px1; ++px)
                                {
                                    const double fx = (double)px + 0.5;
                                    const double w0 = sgn * ((cx2 - bx2) * (fy - by2) - (cy2 - by2) * (fx - bx2));
                                    if (w0 < 0.0) continue;
                                    const double w1 = sgn * ((ax - cx2) * (fy - cy2) - (ay - cy2) * (fx - cx2));
                                    if (w1 < 0.0) continue;
                                    const double w2 = sgn * ((bx2 - ax) * (fy - ay) - (by2 - ay) * (fx - ax));
                                    if (w2 < 0.0) continue;
                                    const double b0 = w0 * invArea, b1 = w1 * invArea, b2 = w2 * invArea;
                                    const double z = b0 * sz[ia] + b1 * sz[ib] + b2 * sz[ic];
                                    const size_t di = (size_t)py * FRAME_PX + px;
                                    if (z <= depth[di]) continue;
                                    // fragment: VegMaterials.createCanopyBakeMaterials
                                    const double part = b0 * mt[(size_t)ia * 4] + b1 * mt[(size_t)ib * 4] + b2 * mt[(size_t)ic * 4];
                                    const double ao = b0 * mt[(size_t)ia * 4 + 1] + b1 * mt[(size_t)ib * 4 + 1]
                                                    + b2 * mt[(size_t)ic * 4 + 1];
                                    const double cr = b0 * mt[(size_t)ia * 4 + 2] + b1 * mt[(size_t)ib * 4 + 2]
                                                    + b2 * mt[(size_t)ic * 4 + 2];
                                    const bool isBark = part < 0.5 || part > 4.5;
                                    const bool isShrub = part > 2.5;
                                    const double stx = b0 * uvX[ia] + b1 * uvX[ib] + b2 * uvX[ic];
                                    const double sty = b0 * uvY[ia] + b1 * uvY[ib] + b2 * uvY[ic];
                                    double bright, leaf, expo;
                                    if (isBark)
                                    {
                                        const double barkN = vegNoise(stx * 30.0, sty * 2.5) * 0.6
                                                           + vegNoise(stx * 6.0, sty * 0.7) * 0.4;
                                        bright = barkN * 0.5 + 0.4; leaf = 0.0; expo = 0.6;
                                    }
                                    else
                                    {
                                        const Leaf4 L = leafSample(leafMips, stx, sty, isShrub ? 2.0 : 0.0,
                                                                   dux, dvx, duy, dvy);
                                        if (!(L.cov > 0.5)) continue;
                                        bright = L.bright; leaf = 1.0; expo = ao;
                                    }
                                    depth[di] = z;
                                    const double nx = b0 * nX[ia] + b1 * nX[ib] + b2 * nX[ic];
                                    const double ny = b0 * nY[ia] + b1 * nY[ib] + b2 * nY[ic];
                                    const double nz = b0 * nZ[ia] + b1 * nZ[ib] + b2 * nZ[ic];
                                    const double nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                                    const double inv = (nl != 0.0) ? 1.0 / nl : 1.0;
                                    const size_t gi2 = (size_t)(cellY + py) * W + cellX + px;
                                    const size_t o4 = gi2 * 4;
                                    A[o4 + 0] = q8(bright);
                                    A[o4 + 1] = q8(leaf);
                                    A[o4 + 2] = q8(cr);
                                    A[o4 + 3] = 255;
                                    B[o4 + 0] = q8(nx * inv * 0.5 + 0.5);
                                    B[o4 + 1] = q8(ny * inv * 0.5 + 0.5);
                                    B[o4 + 2] = q8(nz * inv * 0.5 + 0.5);
                                    B[o4 + 3] = q8(expo);
                                }
                            }
                        }
                    }
                }
            }
        }
        return out;
    }

    // ================================================================== file output
    inline bool writeFileBytes(const std::string& path, const std::vector<unsigned char>& data)
    {
        FILE* fp = std::fopen(path.c_str(), "wb");
        if (!fp) return false;
        const bool ok = std::fwrite(data.data(), 1, data.size(), fp) == data.size();
        std::fclose(fp);
        return ok;
    }
    inline std::string joinPath(const char* dir, const char* name)
    {
        std::string s = dir ? dir : "";
        if (!s.empty() && s[s.size() - 1] != '/' && s[s.size() - 1] != '\\') s += '/';
        s += name;
        return s;
    }
}  // namespace canopy

struct CanopyResult
{
    std::vector<unsigned char> nearBin;
    std::vector<unsigned char> impA, impB;
    int variants;
    long verts;
};

// Generates the reference canopy bake in the port's two on-disk formats (no baked input files).
// seed: island seed, accepted for API symmetry with the other generators (see the header note).
// dumpDir: when non-null, also writes canopy_near.bin / canopy_imp_a.raw / canopy_imp_b.raw there.
inline CanopyResult generateCanopy(int seed = 7, const char* dumpDir = 0)
{
    using namespace canopy;
    (void)seed;

    Geo treeGeo = buildTreeNear(TREE_SEED);
    Geo shrubGeo = buildShrubNear(SHRUB_SEED);
    const Axis treeAxis = axisSphere(treeGeo);
    const Axis shrubAxis = axisSphere(shrubGeo);
    float lobeTable[(TREE_VARIANTS + SHRUB_VARIANTS) * 8];
    buildLobeTable(lobeTable);

    std::vector<Geo> treeVariants, shrubVariants;
    for (int v = 0; v < TREE_VARIANTS; ++v)
        treeVariants.push_back(lobeVariantGeometry(treeGeo, lobeTable, v * 8));
    for (int v = 0; v < SHRUB_VARIANTS; ++v)
        shrubVariants.push_back(lobeVariantGeometry(shrubGeo, lobeTable, (TREE_VARIANTS + v) * 8));

    std::vector<NearVariant> nearVariants;
    for (int v = 0; v < TREE_VARIANTS; ++v) { NearVariant n; n.shrub = 0; n.geo = &treeVariants[v]; nearVariants.push_back(n); }
    for (int v = 0; v < SHRUB_VARIANTS; ++v) { NearVariant n; n.shrub = 1; n.geo = &shrubVariants[v]; nearVariants.push_back(n); }

    CanopyResult result;
    result.variants = (int)nearVariants.size();
    result.verts = 0;
    for (size_t i = 0; i < nearVariants.size(); ++i) result.verts += nearVariants[i].geo->count();
    result.nearBin = buildNearBin(nearVariants, treeAxis, shrubAxis);

    // Leaf-cluster atlas + mips (the bake samples it with the GPU's automatic LOD).
    const std::vector<unsigned char> leafAtlas = generateLeafAtlas(LEAF_SIZE);
    const std::vector<Mip> leafMips = buildLeafMips(leafAtlas, LEAF_SIZE);

    Group groups[2];
    groups[0].variants = &treeVariants; groups[0].centerY = treeAxis.centerY;
    groups[0].radius = treeAxis.radius; groups[0].rh = treeAxis.rh; groups[0].hv = treeAxis.hv;
    groups[0].variantBase = 0;
    groups[1].variants = &shrubVariants; groups[1].centerY = shrubAxis.centerY;
    groups[1].radius = shrubAxis.radius; groups[1].rh = shrubAxis.rh; groups[1].hv = shrubAxis.hv;
    groups[1].variantBase = TREE_VARIANTS;
    const AtlasImages atlas = bakeAtlases(groups, leafMips, (int)nearVariants.size());
    result.impA = atlas.A;
    result.impB = atlas.B;

    if (dumpDir)
    {
        writeFileBytes(joinPath(dumpDir, "canopy_near.bin"), result.nearBin);
        writeFileBytes(joinPath(dumpDir, "canopy_imp_a.raw"), result.impA);
        writeFileBytes(joinPath(dumpDir, "canopy_imp_b.raw"), result.impB);
    }
    return result;
}

}  // namespace twGen

#endif
