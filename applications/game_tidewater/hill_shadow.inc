// ============================================================================ heightfield sun shadow
//
// The reference project's terrain sun shadow (world/TerrainGPU.js:39-43, 128-194, 285-297):
// a 512^2 map over the 2048 m terrain domain (4 m cells). For every cell it marches SUN_STEPS=24
// steps along the sun azimuth (t starts at 24 m, dt 6 m growing 1.22x, reaching ~3 km) and stores
//
//     top = max over the march of h(q) - t * tan(elevation)      (the lowest height that still
//                                                                   sees the light past the hills)
//     occ = distance t of that occluder                           (the penumbra width)
//
// A receiver at P is lit where P.z > top and the edge softens with w = occ * 0.012 + 0.35:
//     terrainSunShadowAt(P) = smoothstep(-w, w, P.z - top)
//
// Reference runs the march as a compute shader; this port runs the same 6.3 M-sample loop on the
// CPU when the key light moves (once per --shot; only on TOD changes interactively) and uploads an
// RG32F 512^2 texture. The shader side is twHillShadow() in shaderlib.inc, folded into
// sampleShadow() so every material that already receives sun shadows (terrain, village, wood,
// props, boat, whale, foliage, ocean) gets the long hill shadows for free -- exactly the reference's
// hookDirectModulation (UnderwaterLighting.js:259-267) / Terrain.js materialSunModulation.
//
// Switches: TW_HILLSHADOW=0 disables the bake and returns 1.0 in the shader (A/B).
#ifndef TW_HILL_SHADOW_INC
#define TW_HILL_SHADOW_INC

#include <vector>
#include <map>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>

// Texture unit for the hill-shadow map. Units 0..31 are all in use somewhere in this build:
//   0-1 ocean HeightMap/WaveTex + village wood; 2-4 shadow cascades; 5-8 village PBR maps (and the
//   impostor rig); 9-16 terrain/palm/props/village; 17/21/22 cloud volumes; 18 canopy leaf atlas;
//   19-20 canopy impostor atlases; 23-24 prop/sign atlases (24 also ocean WaveDeriv); 25 sand
//   detail/whale albedo/ocean foam; 26 sky LUT + boat/whale maps; 27 terrain foam + ocean scene
//   copy; 28 ocean scene-copy depth; 29-31 shore sim / spray / breakers / reef.
// Unit 5 is free on every material that receives the hill shadow EXCEPT the village PBR materials
// (they bind PAINT_N at 5); those use 19 instead (free on the village StateSets). twHill::apply()
// picks the unit per StateSet, so the ocean's sceneCopyDepth at 28 and the sky LUT at 26 are never
// overwritten. (Binding 28 here broke the ocean first: the sea sampled the hill map as its
// refraction depth, and the hill map sampled the scene-copy depth -> the whole bay read as shadow.)
static const int TU_HILL_SHADOW = 5;
static const int TU_HILL_SHADOW_ALT = 19;

namespace twHill
{
static const int   N = 512;              // reference SUN_N
static const float ORIGIN = -1024.0f;    // reference terrain origin (-terrainSize/2)
static const float SIZE = 2048.0f;       // reference terrainSize
static const float T0 = 24.0f;           // reference SUN_T0: nearer occluders are the shadow map's job
static const float DT0 = 6.0f;           // reference SUN_DT0
static const float GROWTH = 1.22f;       // reference SUN_GROWTH
static const int   STEPS = 24;           // reference SUN_STEPS (~3 km)

static bool g_enabled = true;
static bool g_inited = false;
static bool g_baked = false;
static osg::Vec3 g_lastSun(0.0f, 0.0f, -2.0f);
static std::vector<float> g_h;           // N*N coarse heights (4 m cells at their centres)
static std::vector<float> g_data;        // N*N*2: (top, occ)
static osg::ref_ptr<osg::Texture2D> g_tex;
static osg::ref_ptr<osg::Image> g_img;   // persistent image: memcpy + dirty() per bake
static osg::ref_ptr<osg::Uniform> g_uParams, g_uOn;
static std::map<const osg::StateSet*, int> g_unitOf;   // chosen texture unit per material StateSet

static inline float heightAt(float x, float y)
{
    // Bilinear over the coarse height grid (the reference samples its 4 m height texture with
    // hardware filtering + mips; bilinear at base level is the same field without the LOD blur).
    const float s = (SIZE / (float)N);
    float gx = (x - ORIGIN) / s - 0.5f;
    float gy = (y - ORIGIN) / s - 0.5f;
    if (gx < 0.0f) gx = 0.0f; else if (gx > (float)N - 1.001f) gx = (float)N - 1.001f;
    if (gy < 0.0f) gy = 0.0f; else if (gy > (float)N - 1.001f) gy = (float)N - 1.001f;
    const int i = (int)gx, j = (int)gy;
    const float tx = gx - (float)i, ty = gy - (float)j;
    const float* row0 = &g_h[(size_t)j * N + i];
    const float* row1 = row0 + N;
    const float a = row0[0] + (row0[1] - row0[0]) * tx;
    const float b = row1[0] + (row1[1] - row1[0]) * tx;
    return a + (b - a) * ty;
}

static void init()
{
    if (g_inited) return;
    g_inited = true;
    if (const char* e = std::getenv("TW_HILLSHADOW"))
        if (std::atoi(e) == 0) g_enabled = false;

    // Silhouette height grid, sampled once (262k islandHeight() calls; ~10 ms at start-up).
    g_h.resize((size_t)N * N);
    for (int j = 0; j < N; ++j)
    {
        const float y = ORIGIN + ((float)j + 0.5f) * (SIZE / (float)N);
        for (int i = 0; i < N; ++i)
        {
            const float x = ORIGIN + ((float)i + 0.5f) * (SIZE / (float)N);
            g_h[(size_t)j * N + i] = islandHeight(x, y);
        }
    }
    g_data.assign((size_t)N * N * 2, 0.0f);

    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);
    tex->setUnRefImageDataAfterApply(false);
    // One persistent Image, updated in place with memcpy + dirty() (the boat wake / shore field
    // pattern). Swapping a fresh Image + dirtyTextureObject() left the shaders reading the initial
    // zero image: the material StateSets hold the same Texture pointer, so OSG never re-applied
    // the texture attribute, and the sampled top was 0 everywhere (the bay/seabed read as shadow).
    g_img = new osg::Image;
    g_img->allocateImage(N, N, 1, GL_RG, GL_FLOAT);
    g_img->setInternalTextureFormat(GL_RG32F);
    std::memset(g_img->data(), 0, (size_t)N * N * 2 * sizeof(float));
    tex->setImage(g_img.get());
    tex->setTextureSize(N, N);
    g_tex = tex;
    g_uParams = new osg::Uniform("twHillParams", osg::Vec4(ORIGIN, ORIGIN, 1.0f / SIZE, (float)N));
    g_uOn = new osg::Uniform("twHillShadowOn", g_enabled ? 1.0f : 0.0f);
    OSG_NOTICE << "[Tidewater] hill shadow: " << N << "^2 heightfield, " << STEPS
               << " steps, " << (g_enabled ? "enabled" : "off (TW_HILLSHADOW=0)")
               << std::endl;
}

// Add the hill-shadow inputs to one material (called from applyShadowUniforms).
static void apply(osg::StateSet* ss)
{
    init();
    if (!ss) return;
    int unit = TU_HILL_SHADOW;
    std::map<const osg::StateSet*, int>::iterator it = g_unitOf.find(ss);
    if (it != g_unitOf.end()) unit = it->second;
    else
    {
        // Pick the first candidate unit this StateSet does not already bind (village PBR materials
        // hold 5-8; 19 is their free one; 23/24 are the next fallbacks for anything else).
        static const int cand[4] = { TU_HILL_SHADOW, TU_HILL_SHADOW_ALT, 23, 24 };
        for (int k = 0; k < 4; ++k)
        {
            if (!ss->getTextureAttribute(cand[k], osg::StateAttribute::TEXTURE))
            {
                unit = cand[k];
                break;
            }
        }
        g_unitOf[ss] = unit;
    }
    // The sampler unit differs per material, so the uniform cannot be shared: one object per SS.
    ss->addUniform(new osg::Uniform("twHillShadowTex", unit));
    ss->addUniform(g_uParams.get());
    ss->addUniform(g_uOn.get());
    ss->setTextureAttributeAndModes(unit, g_tex.get(), osg::StateAttribute::ON);
}

// Re-bake when the key light moved (reference updateSunShadow: 0.0015 rad threshold).
static void update(const osg::Vec3& sunDir)
{
    init();
    if (!g_enabled) return;
    if (g_baked && (sunDir - g_lastSun).length() < 0.0015f) return;
    g_lastSun = sunDir;
    g_baked = true;

    const float lxz = std::sqrt(sunDir.x() * sunDir.x() + sunDir.y() * sunDir.y());
    if (lxz < 1e-4f || sunDir.z() < 0.0005f)
    {
        // Key light at/below the horizon: the reference's tanEl collapses to 0 and would put the
        // whole island in the hills' shadow; direct light is already zero there.
        g_data.assign((size_t)N * N * 2, 0.0f);
        for (size_t i = 0; i < (size_t)N * N; ++i) g_data[i * 2] = -1e4f;
    }
    else
    {
        const float dirx = sunDir.x() / lxz, diry = sunDir.y() / lxz;
        const float tanEl = sunDir.z() / lxz;
        const float cell = SIZE / (float)N;
        const float ox = ORIGIN + 0.5f * cell, oy = ORIGIN + 0.5f * cell;
        for (int j = 0; j < N; ++j)
        {
            const float y = oy + (float)j * cell;
            for (int i = 0; i < N; ++i)
            {
                const float x = ox + (float)i * cell;
                float top = -1e4f, occ = 0.0f;
                float t = T0, dt = DT0;
                for (int k = 0; k < STEPS; ++k)
                {
                    const float qx = x + dirx * t, qy = y + diry * t;
                    const float v = heightAt(qx, qy) - t * tanEl;
                    if (v > top) { top = v; occ = t; }
                    dt *= GROWTH;
                    t += dt;
                }
                const size_t o = ((size_t)j * N + i) * 2;
                g_data[o] = top;
                g_data[o + 1] = occ;
            }
        }
    }

    // Update the persistent image in place; dirty() bumps its modified count so OSG re-subloads
    // it on the next material StateSet apply.
    std::memcpy(g_img->data(), g_data.data(), g_data.size() * sizeof(float));
    g_img->dirty();

    if (const char* lg = std::getenv("TW_HILLLOG"))
    {
        if (lg[0] == '1' || lg[0] == '2')
            OSG_NOTICE << "[Tidewater] hill shadow baked: sunDir = " << sunDir
                       << " elev = " << (std::atan2(sunDir.z(), lxz) * 180.0f / (float)M_PI)
                       << " deg" << std::endl;
        if (lg[0] == '2')
        {
            // Probe the baked map at a few world points (pier, beach, bay, village, hillside) so a
            // wrong lookup/domain can be separated from a wrong bake: the value printed is exactly
            // what twHillShadow()'s bilinear fetch would read.
            static const float probe[6][3] = {
                { -75.0f, -10.0f, 0.0f }, { -15.0f, -58.0f, 0.5f }, { -60.0f, 40.0f, 0.0f },
                { -62.0f, -62.0f, 5.0f }, { -20.0f, -150.0f, 8.0f }, { 0.0f, 0.0f, 0.0f } };
            for (int p = 0; p < 6; ++p)
            {
                const float wx = probe[p][0], wy = probe[p][1], wz = probe[p][2];
                const float cell = SIZE / (float)N;
                float gx = (wx - ORIGIN) / cell - 0.5f, gy = (wy - ORIGIN) / cell - 0.5f;
                if (gx < 0.0f) gx = 0.0f; else if (gx > (float)N - 1.001f) gx = (float)N - 1.001f;
                if (gy < 0.0f) gy = 0.0f; else if (gy > (float)N - 1.001f) gy = (float)N - 1.001f;
                const int ix = (int)gx, iy = (int)gy;
                const float tx = gx - ix, ty = gy - iy;
                const size_t o = ((size_t)iy * N + ix) * 2;
                const float top = g_data[o] + (g_data[o + 2] - g_data[o]) * tx;
                const float top2 = g_data[o + N * 2] + (g_data[o + N * 2 + 2] - g_data[o + N * 2]) * tx;
                const float topB = top + (top2 - top) * ty;
                const float occ = g_data[o + 1];
                const float w = occ * 0.012f + 0.35f;
                const float vis = std::min(1.0f, std::max(0.0f, (wz - topB + w) / (2.0f * w)));
                OSG_NOTICE << "[Tidewater] hill probe(" << wx << "," << wy << "," << wz
                           << ") cell=" << ix << "," << iy << " top=" << topB
                           << " occ=" << occ << " vis=" << vis * vis * (3.0f - 2.0f * vis)
                           << std::endl;
            }
        }
    }
}

} // namespace twHill

#endif
