// ============================================================================ textures
//
// Every map here is synthesised on the CPU at start-up so the demo stays a single binary, and
// every one of them tiles seamlessly: the value-noise lattice wraps on an integer period and
// the patterns that use sin() complete an integer number of cycles across the tile. The maps
// are sampled with WRAP_REPEAT over a few metres of ground, so a visible seam would be obvious.
//
// Palette convention: albedo is authored around a mean of ~0.60, and the shaders divide by that
// mean before multiplying it into the per-vertex tint. That keeps the authored colour of the
// scene (which the vertex colours carry) and makes the maps pure detail.

#ifndef TW_TEXTURES_INC
#define TW_TEXTURES_INC

#include "gen/tw_gen_tex.h"
#include "gen/tw_gen_cloud.h"
#include "gen/tw_gen_detail.h"

#include <osg/Texture3D>

static inline float twLattice(int x, int y, int seed)
{
    unsigned int n = (unsigned int)(x * 374761393 + y * 668265263 + seed * 144665);
    n = (n ^ (n >> 13)) * 1274126177u;
    n ^= n >> 16;
    return (n & 0xffff) / 65535.0f;
}

static inline int twWrap(int v, int period)
{
    int m = v % period;
    return (m < 0) ? m + period : m;
}

static float twNoise(float x, float y, int period, int seed)
{
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float a = twLattice(twWrap(ix, period), twWrap(iy, period), seed);
    float b = twLattice(twWrap(ix + 1, period), twWrap(iy, period), seed);
    float c = twLattice(twWrap(ix, period), twWrap(iy + 1, period), seed);
    float d = twLattice(twWrap(ix + 1, period), twWrap(iy + 1, period), seed);
    float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
    return ab + (cd - ab) * fy;
}

static float twFbm(float x, float y, int period, int octaves, int seed)
{
    float sum = 0.0f, amp = 0.5f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amp * twNoise(x, y, period, seed + i * 131);
        norm += amp;
        x *= 2.0f; y *= 2.0f; period *= 2; amp *= 0.5f;
    }
    return sum / std::max(norm, 1e-6f);
}

struct TextureSet
{
    osg::ref_ptr<osg::Texture2D> sandAlbedo, sandNormal, sandMacro;
    // Reference terrainDetailTex (world/terrain/DetailTextures.js): 512^2 RGBA8 heights,
    // R rock / G soil / B sand / A fbm. Sampled at several scales and rotations by the terrain
    // material instead of the old 4 m sand tile; the sand/rock/soil layers read different channels.
    osg::ref_ptr<osg::Texture2D> terrainDetail;
    osg::ref_ptr<osg::Texture2D> grassBlade;
    osg::ref_ptr<osg::Texture2D> barkAlbedo, barkNormal;
    osg::ref_ptr<osg::Texture2D> frondAlbedo;
    osg::ref_ptr<osg::Texture2D> leafBroad;
    // 64^3 RGBA volume lifted from the reference project (Sky Pro base shape: three octaves of
    // gradient noise in R/G/B). Clouds are the one thing that cannot be improvised from a 2D fbm:
    // a cumulus top is a stack of cauliflower lobes, and that silhouette is what the volume buys.
    osg::ref_ptr<osg::Texture3D> cloudShape;
    // The reference's baked foam pattern (ocean/FoamTexture.js): R density field, G bubbles,
    // B mottling, A streaks. The water shader thresholds the density against the local foam
    // coverage, which is what makes foam grow, tear into lace and dissolve.
    osg::ref_ptr<osg::Texture2D> foamPattern;
    // Baked cumulus field, 48 km x 48 km, RGBA8: RGB = lit colour, A = coverage. A 2-D threshold
    // on fbm cannot make a flat-based, domed cumulus; this map is built from lobes with a height
    // field, so the silhouette is right before the shader ever samples it.
    osg::ref_ptr<osg::Texture2D> cloudMap;
    // The cloud deck's weather field, baked by round15/tools/bake_weather.py: the reference's
    // 1024^2 weather map (SkyProClouds.js WEATHER_WGSL: 4-cell 5-octave mass + 6-cell 6-octave
    // detail, one tile per shape.weatherScale = 29 km) as a tileable 512^2 R8-style map. The volume
    // march reads it once per sample; without it every sample would pay six Perlin octaves.
    osg::ref_ptr<osg::Texture2D> cloudWeather;
    // Title-screen overlay, baked by make_title.py: the bottom scrim plus the copy, in one RGBA
    // texture that post.frag blends over the graded frame.
    osg::ref_ptr<osg::Texture2D> titleOverlay;
    // The reference's photoscanned prop atlas (models/props/props.bin + p_*_a.jpg, baked by
    // round16/tools/bake_props.py): 2048^2, a 4x4 grid of 512 px albedo cells, cell i = layer i.
    osg::ref_ptr<osg::Texture2D> propAtlas;
    // The reference's hand-painted sign atlas (models/props/signs.png, 2048x1024): the stall's
    // "JOE'S FRESH FISH" board, the price chalkboard and the scale's dial, alpha = the paint.
    osg::ref_ptr<osg::Texture2D> signAtlas;
};

static TextureSet g_tex;

// Texture units, kept in one place so the C++ side and the shaders cannot drift apart. The three
// shadow cascades come first because the common GLSL block addresses them by name.
static const int TU_SHADOW0 = 2;
static const int TU_SHADOW1 = 3;
static const int TU_SHADOW2 = 4;
static const int TU_IMPOSTOR0 = 5;      // 5..8 = four impostor variants
static const int TU_SAND_ALBEDO = 9;
static const int TU_SAND_NORMAL = 10;
static const int TU_GRASS_BLADE = 11;
static const int TU_BARK_ALBEDO = 12;
static const int TU_BARK_NORMAL = 13;
static const int TU_FROND_ALBEDO = 14;
static const int TU_SAND_MACRO = 15;
static const int TU_LEAF_BROAD = 16;    // banana / elephant-ear / monstera leaflet map
static const int TU_CLOUD_SHAPE = 17;   // 64^3 base-shape volume for the cloud deck
static const int TU_LEAF_CLUSTER = 18;  // 2x2 leaf-cluster card atlas for the tree canopy
static const int TU_CANOPY_IMP_A = 19; // octahedral impostor atlas: brightness / leaf flag / card random
static const int TU_CANOPY_IMP_B = 20; // octahedral impostor atlas: plant-local normal + exposure
static const int TU_CLOUD_MAP = 21;    // baked cumulus field, 48 km, RGBA
static const int TU_CLOUD_WEATHER = 22; // 29 km tileable weather field for the volume march
static const int TU_PROP_ATLAS = 23;    // scanned prop albedo atlas (15 x 512^2 cells)
static const int TU_SIGN_ATLAS = 24;    // hand-painted stall sign / chalkboard / dial atlas
static const int TU_TERRAIN_DETAIL = 25; // 512^2 RGBA detail heights (rock/soil/sand/fbm)
static const int TU_TERRAIN_FOAM = 27;   // foamPattern (R density, G bubbles, B mottle, A streaks)

static osg::Texture2D* twWrapTexture(osg::Image* image, bool repeatV)
{
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(image);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    tex->setWrap(osg::Texture::WRAP_T, repeatV ? osg::Texture::REPEAT
                                               : osg::Texture::CLAMP_TO_EDGE);
    tex->setMaxAnisotropy(8.0f);
    tex->setUseHardwareMipMapGeneration(true);
    tex->setUnRefImageDataAfterApply(false);
    return tex.release();
}

// Turn a height field into a tangent-space normal map. The strength is calibrated from the RMS
// gradient instead of hand-tuned, so the ripples read as ripples whichever octaves are fed in.
static osg::Image* twNormalFromHeight(const std::vector<float>& h, int size, float targetSlope)
{
    std::vector<float> gx(size * size), gy(size * size);
    double acc = 0.0;
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            int xm = twWrap(x - 1, size), xp = twWrap(x + 1, size);
            int ym = twWrap(y - 1, size), yp = twWrap(y + 1, size);
            float dx = h[y * size + xp] - h[y * size + xm];
            float dy = h[yp * size + x] - h[ym * size + x];
            gx[y * size + x] = dx;
            gy[y * size + x] = dy;
            acc += (double)dx * dx + (double)dy * dy;
        }
    }
    float rms = std::sqrt((float)(acc / (double)(size * size)));
    float k = targetSlope / std::max(rms, 1e-6f);

    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(size, size, 1, GL_RGB, GL_UNSIGNED_BYTE);
    img->setInternalTextureFormat(GL_RGB8);
    unsigned char* d = img->data();
    for (int i = 0; i < size * size; ++i)
    {
        osg::Vec3 n(-gx[i] * k, -gy[i] * k, 1.0f);
        n.normalize();
        d[i * 3 + 0] = (unsigned char)((n.x() * 0.5f + 0.5f) * 255.0f);
        d[i * 3 + 1] = (unsigned char)((n.y() * 0.5f + 0.5f) * 255.0f);
        d[i * 3 + 2] = (unsigned char)((n.z() * 0.5f + 0.5f) * 255.0f);
    }
    return img.release();
}

// --------------------------------------------------------------------------------- sand
// Grain is ~0.3 mm and wind ripples are ~12 cm apart, so a 4 m tile holding both has to be
// 512 px (8 mm/texel) before the ripples even resolve. The sub-texel grain is what the shader's
// procedural speckle is still there for.
static void twBuildSand(int size)
{
    std::vector<float> height(size * size), macro_(size * size), grain_(size * size),
                       grit_(size * size), ripple_(size * size);

    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            float macro = twFbm(u * 4.0f, v * 4.0f, 4, 5, 11);
            // ~44 crests across the 4 m tile = one ripple every 9 cm, warped so they are not a
            // sine grating. This is the wavelength that reads as sand and not as corduroy.
            // The warp has to span SEVERAL crests, not half of one: a 0.62-cycle phase offset bends
            // the ridges a little but leaves their spacing identical everywhere, and a perfect
            // spacing is exactly what the eye reads as machine-cut. Three cycles of wander plus a
            // slow diagonal tilt gives ridges that fork, fade and run out, the way wind makes them.
            float warp = 3.4f * macro
                       + 0.85f * std::sin(u * 3.1f + v * 1.7f)
                       + 0.55f * std::sin(u * 7.3f - v * 5.1f);
            // Some of the beach carries no ripples at all -- the swash plane, the trodden paths.
            float rippled = smoothstepf(0.34f, 0.68f, twFbm(u * 2.0f, v * 2.0f, 2, 4, 47));
            float ripple = 0.5f + 0.5f * std::sin(6.2831853f * (v * 44.0f + warp));
            ripple = 0.5f + (ripple - 0.5f) * rippled;
            float grain = twFbm(u * 64.0f, v * 64.0f, 64, 4, 23);
            float grit = twNoise(u * 200.0f, v * 200.0f, 200, 29);
            int i = y * size + x;
            macro_[i] = macro; grain_[i] = grain; grit_[i] = grit; ripple_[i] = ripple;
            // The ripples only carry a twentieth of the height field and the fine grain does the
            // rest: at a low sun their slopes catch far too much light if they dominate, and a
            // beach with strong even ripples reads as corduroy, not as sand.
            // The ripples are 9 cm crests. Beyond a few metres they are below one pixel and the
            // normal map turned their aliasing into the diagonal corduroy that covered the wet
            // sand. They are a detail cue, not the surface: keep them small enough that the mip
            // chain absorbs them instead of the eye integrating the moire.
            height[i] = 0.16f * macro + 0.012f * ripple + 0.55f * grain + 0.28f * grit;
        }
    }

    osg::ref_ptr<osg::Image> alb = new osg::Image;
    alb->allocateImage(size, size, 1, GL_RGB, GL_UNSIGNED_BYTE);
    alb->setInternalTextureFormat(GL_RGB8);
    unsigned char* d = alb->data();
    for (int i = 0; i < size * size; ++i)
    {
        // Mean lands on ~0.60, which is what the shader divides by, so the map only ever
        // modulates the authored sand colour instead of shifting it. Kept nearly neutral now: the
        // old (0.650, 0.607, 0.516) tint had R/B = 1.26 of its own, and multiplied into the warm
        // vertex colour and the warm key it was the last stop that turned the beach orange. The
        // hue belongs to the lighting.
        osg::Vec3 c(0.628f, 0.616f, 0.592f);
        c *= 0.93f + 0.13f * macro_[i] + 0.07f * (grain_[i] - 0.5f)
                    + 0.09f * (grit_[i] - 0.5f);
        c *= 0.992f + 0.016f * ripple_[i];         // crests are wind-cleaned, slightly brighter
        if (grit_[i] > 0.984f)                     // the odd shell fragment
            c = mix3(c, osg::Vec3(0.900f, 0.870f, 0.800f), 0.45f);
        else if (grit_[i] < 0.020f)                // the odd dark mineral grain
            c = mix3(c, osg::Vec3(0.420f, 0.380f, 0.330f), 0.38f);
        d[i * 3 + 0] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.x())) * 255.0f);
        d[i * 3 + 1] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.y())) * 255.0f);
        d[i * 3 + 2] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.z())) * 255.0f);
    }

    g_tex.sandAlbedo = twWrapTexture(alb.get(), true);
    g_tex.sandNormal = twWrapTexture(twNormalFromHeight(height, size, 0.155f), true);

    // The 4 m tile has to be broken up somehow, or the beach turns into a grid at 20 m. Sampling
    // the same map eight times wider would repeat the 12 cm ripples at 96 cm, which reads as
    // corduroy, so the macro layer is its own smooth map with no ripples in it at all.
    const int msz = 256;
    osg::ref_ptr<osg::Image> macro = new osg::Image;
    macro->allocateImage(msz, msz, 1, GL_RGB, GL_UNSIGNED_BYTE);
    macro->setInternalTextureFormat(GL_RGB8);
    unsigned char* md = macro->data();
    for (int y = 0; y < msz; ++y)
    {
        for (int x = 0; x < msz; ++x)
        {
            float u = (x + 0.5f) / msz, v = (y + 0.5f) / msz;
            float a = twFbm(u * 3.0f, v * 3.0f, 3, 4, 101);
            float b = twFbm(u * 9.0f, v * 9.0f, 9, 3, 137);
            osg::Vec3 c = osg::Vec3(0.628f, 0.616f, 0.592f)
                        * (0.92f * (0.90f + 0.18f * a + 0.10f * (b - 0.5f)));
            md[(y * msz + x) * 3 + 0] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.x())) * 255.0f);
            md[(y * msz + x) * 3 + 1] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.y())) * 255.0f);
            md[(y * msz + x) * 3 + 2] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.z())) * 255.0f);
        }
    }
    g_tex.sandMacro = twWrapTexture(macro.get(), true);
}

// The reference's shared terrain detail map (world/terrain/DetailTextures.js): one tileable 512^2
// RGBA height field, R rock plates / G soil litter / B sand grains+pebbles / A smooth fbm. The
// sand material samples B for grain and A for the 0.63 / 1.9 / 6.7 / 47 / 173 m macro scales; the
// soil (G) and rock (R) channels are read by the wrack / swash-lace / rock layers. Seamlessly
// tileable by construction (periodic lattice noise + periodic Voronoi), so no 4 m repeat.
static void twBuildTerrainDetail(int size)
{
    twGen::DetailResult d = twGen::generateDetail(size);
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(d.w, d.h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    img->setInternalTextureFormat(GL_RGBA8);
    std::memcpy(img->data(), d.rgba.data(), d.rgba.size());
    g_tex.terrainDetail = twWrapTexture(img.get(), true);
    OSG_NOTICE << "[Tidewater] terrain detail generated: " << d.w << "x" << d.h << std::endl;
}

// --------------------------------------------------------------------------- grass blade
// u runs across the blade, v from root (0) to tip (1). Only the v axis has to look right; the
// blade is 2 cm wide on screen so a full texture there is wasted, but the fibre streaks are what
// stop the blades reading as flat ribbons.
static void twBuildGrassBlade(int w, int h)
{
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(w, h, 1, GL_RGB, GL_UNSIGNED_BYTE);
    img->setInternalTextureFormat(GL_RGB8);
    unsigned char* d = img->data();
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
            float fibre = twFbm(u * 3.0f, v * 1.7f, 3, 4, 41);
            osg::Vec3 c = mix3(osg::Vec3(0.135f, 0.215f, 0.062f),
                               osg::Vec3(0.585f, 0.625f, 0.215f),
                               std::pow(v, 0.78f));
            c *= 0.84f + 0.34f * fibre;
            c = mix3(c, osg::Vec3(0.680f, 0.660f, 0.320f),
                     smoothstepf(0.88f, 1.0f, v) * 0.28f);
            int i = (y * w + x) * 3;
            d[i + 0] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.x())) * 255.0f);
            d[i + 1] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.y())) * 255.0f);
            d[i + 2] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.z())) * 255.0f);
        }
    }
    g_tex.grassBlade = twWrapTexture(img.get(), false);
}

// ---------------------------------------------------------------------------- palm bark
// Horizontal leaf scars (palms leave a ring each time a frond drops) plus vertical fibres.
static void twBuildBark(int size)
{
    std::vector<float> height(size * size);
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            float band = v * 7.0f;
            float fr = band - std::floor(band);
            float ring = std::exp(-std::pow((fr - 0.5f) / 0.16f, 2.0f));
            float fibre = twFbm(u * 9.0f, v * 3.0f, 9, 5, 61);
            float crack = twFbm(u * 6.0f, v * 1.0f, 6, 4, 67);
            height[y * size + x] = 0.45f * fibre + 0.30f * (1.0f - ring) + 0.25f * crack;
        }
    }

    osg::ref_ptr<osg::Image> alb = new osg::Image;
    alb->allocateImage(size, size, 1, GL_RGB, GL_UNSIGNED_BYTE);
    alb->setInternalTextureFormat(GL_RGB8);
    unsigned char* d = alb->data();
    for (int i = 0; i < size * size; ++i)
    {
        osg::Vec3 c(0.238f, 0.186f, 0.124f);
        c *= 0.55f + 0.58f * height[i];
        d[i * 3 + 0] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.x())) * 255.0f);
        d[i * 3 + 1] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.y())) * 255.0f);
        d[i * 3 + 2] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.z())) * 255.0f);
    }

    g_tex.barkAlbedo = twWrapTexture(alb.get(), true);
    g_tex.barkNormal = twWrapTexture(twNormalFromHeight(height, size, 0.75f), true);
}

// -------------------------------------------------------------------------- palm frond
// u runs across the frond (rachis down the middle at u = 0.5), v along it. The alpha channel
// carries the gaps between leaflets, which is what turns a flat strip into a palm frond: the
// shader discards there, so the silhouette is lacy instead of solid.
static void twBuildFrond(int size)
{
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(size, size, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    img->setInternalTextureFormat(GL_RGBA8);
    unsigned char* d = img->data();
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            float s = (u - 0.5f) * 2.0f;          // -1 .. 1 across the frond
            float au = std::fabs(s);

            // Leaflets sweep back from the rachis, so the phase shifts with |u - 0.5|.
            // 6 leaflets per tile and the shift is what makes them diagonal.
            float t = v * 6.0f + au * 1.15f;
            float fr = t - std::floor(t);
            float blade = smoothstepf(0.00f, 0.12f, fr) * smoothstepf(0.92f, 0.66f, fr);
            blade *= 1.0f - smoothstepf(0.78f, 1.00f, au);   // leaflet tips taper off
            float rachis = 1.0f - smoothstepf(0.050f, 0.105f, au);
            float mottle = twFbm(u * 20.0f, v * 6.0f, 20, 3, 71);
            float alpha = std::max(blade, rachis);
            alpha -= 0.10f * (mottle - 0.5f);                  // ragged, organic edge

            osg::Vec3 c(0.133f, 0.290f, 0.070f);
            c *= 0.74f + 0.34f * mottle;
            c = mix3(c, osg::Vec3(0.360f, 0.500f, 0.150f), smoothstepf(0.45f, 0.95f, au) * 0.55f);
            c = mix3(c, osg::Vec3(0.240f, 0.255f, 0.090f), rachis * 0.55f);

            int i = (y * size + x) * 4;
            d[i + 0] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.x())) * 255.0f);
            d[i + 1] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.y())) * 255.0f);
            d[i + 2] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.z())) * 255.0f);
            d[i + 3] = (unsigned char)(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f);
        }
    }
    g_tex.frondAlbedo = twWrapTexture(img.get(), true);
}

// ------------------------------------------------------------------------ broadleaf map
// One map serves banana, elephant ear and monstera: an ovate leaf with a midrib, pinnate veins
// and irregular splits along the margin. u runs across the leaf (midrib at 0.5), v from base to
// tip, and the alpha channel is the outline, so a strip of geometry becomes a leaf.
static void twBuildBroadLeaf(int size)
{
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(size, size, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    img->setInternalTextureFormat(GL_RGBA8);
    unsigned char* d = img->data();
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            float s = (u - 0.5f) * 2.0f;
            // Lanceolate outline: narrow at the base, widest around v = 0.45, tapered tip.
            float w = (0.34f + 0.62f * std::sin(3.14159265f * std::pow(v, 0.72f)))
                    * (1.0f - smoothstepf(0.94f, 1.0f, v));
            // Splits: two notches cut in from each side, like a monstera.
            float notch = 1.0f;
            float nn = std::fabs(std::sin(v * 3.14159265f * 3.0f));
            notch = 1.0f + (0.78f - 1.0f) * smoothstepf(0.55f, 0.95f, nn) * smoothstepf(0.30f, 0.55f, v);
            float edge = std::fabs(s) / std::max(w * notch, 1e-3f);
            float alpha = 1.0f - smoothstepf(0.94f, 1.02f, edge);
            // A couple of see-through windows, which is what reads as monstera at a distance.
            float window = twFbm(u * 9.0f, v * 7.0f, 9, 3, 313);
            if (window > 0.72f && std::fabs(s) > 0.30f) alpha *= 0.0f;

            float rib = 1.0f - smoothstepf(0.03f, 0.09f, std::fabs(s));
            float vein = 0.0f;
            {
                float t = v * 9.0f + std::fabs(s) * 2.2f;
                float fr = t - std::floor(t);
                vein = (1.0f - smoothstepf(0.0f, 0.16f, std::fabs(fr - 0.5f))) * 0.35f;
            }
            float mottle = twFbm(u * 14.0f, v * 11.0f, 14, 4, 317);

            osg::Vec3 c(0.100f, 0.245f, 0.055f);
            c *= 0.72f + 0.52f * mottle;
            c = mix3(c, osg::Vec3(0.205f, 0.380f, 0.095f), smoothstepf(0.20f, 0.95f, std::fabs(s)) * 0.5f);
            c = mix3(c, osg::Vec3(0.330f, 0.415f, 0.150f), rib * 0.55f + vein);
            // A few leaves are senescent: yellow-brown rim.
            c = mix3(c, osg::Vec3(0.360f, 0.330f, 0.120f),
                     smoothstepf(0.80f, 1.0f, edge) * smoothstepf(0.55f, 0.95f, mottle) * 0.45f);

            int i = (y * size + x) * 4;
            d[i + 0] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.x())) * 255.0f);
            d[i + 1] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.y())) * 255.0f);
            d[i + 2] = (unsigned char)(std::max(0.0f, std::min(1.0f, c.z())) * 255.0f);
            d[i + 3] = (unsigned char)(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f);
        }
    }
    g_tex.leafBroad = twWrapTexture(img.get(), true);
}

// The reference ships its cloud base shape as a 64-cube RGBA8 volume (three octaves of gradient
// noise, gzip'd with a small header). The base mip is extracted once into cloudshape64.raw so the
// demo can map it straight into a GL_TEXTURE_3D; the driver rebuilds the mip chain at load.
static bool twLoadCloudShape(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        const int dim = 64;
        std::vector<unsigned char> gen = twGen::generateCloudShape64();
        if (gen.size() != (size_t)dim * dim * dim * 4) return false;
        unsigned char* data = (unsigned char*)std::malloc(gen.size());
        std::memcpy(data, gen.data(), gen.size());
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->setImage(dim, dim, dim, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, data, osg::Image::USE_MALLOC_FREE);
        osg::ref_ptr<osg::Texture3D> tex = new osg::Texture3D;
        tex->setImage(img.get());
        tex->setFilter(osg::Texture3D::MIN_FILTER, osg::Texture3D::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture3D::MAG_FILTER, osg::Texture3D::LINEAR);
        tex->setWrap(osg::Texture3D::WRAP_S, osg::Texture3D::REPEAT);
        tex->setWrap(osg::Texture3D::WRAP_T, osg::Texture3D::REPEAT);
        tex->setWrap(osg::Texture3D::WRAP_R, osg::Texture3D::REPEAT);
        tex->setUseHardwareMipMapGeneration(true);
        tex->setUnRefImageDataAfterApply(false);
        g_tex.cloudShape = tex;
        OSG_NOTICE << "[Tidewater] cloud shape volume generated: " << dim << "^3" << std::endl;
        return true;
    }
    const int dim = 64;
    const size_t bytes = (size_t)dim * dim * dim * 4;
    unsigned char* data = (unsigned char*)std::malloc(bytes);
    if (!data) { std::fclose(f); return false; }
    const size_t got = std::fread(data, 1, bytes, f);
    std::fclose(f);
    if (got != bytes) { std::free(data); return false; }

    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->setImage(dim, dim, dim, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE,
                  data, osg::Image::USE_MALLOC_FREE);
    osg::ref_ptr<osg::Texture3D> tex = new osg::Texture3D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture3D::MIN_FILTER, osg::Texture3D::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture3D::MAG_FILTER, osg::Texture3D::LINEAR);
    tex->setWrap(osg::Texture3D::WRAP_S, osg::Texture3D::REPEAT);
    tex->setWrap(osg::Texture3D::WRAP_T, osg::Texture3D::REPEAT);
    tex->setWrap(osg::Texture3D::WRAP_R, osg::Texture3D::REPEAT);
    tex->setUseHardwareMipMapGeneration(true);
    tex->setUnRefImageDataAfterApply(false);
    g_tex.cloudShape = tex;
    OSG_NOTICE << "[Tidewater] cloud shape volume loaded: " << dim << "^3" << std::endl;
    return true;
}

// Load the baked foam pattern. 1024x1024 RGBA8, tileable, mipmapped with anisotropy: the sea is
// seen at grazing angles everywhere, which is where an isotropic mip chain blurs the far field.
// The foam atlas is a tileable procedural field (reference: ocean/FoamTexture.js, a WGSL compute
// kernel). It is regenerated here when the baked .raw is absent, so the sea keeps its foam detail
// on a checkout without the asset drop.
static osg::Image* twMakeFoamImage()
{
    twGen::TexResult r = twGen::generateFoamPattern(1024);
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(r.w, r.h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    std::memcpy(img->data(), r.rgba.data(), r.rgba.size());
    OSG_NOTICE << "[Tidewater] foam pattern generated: " << r.w << "^2 RGBA8" << std::endl;
    return img.release();
}

static void twLoadFoamPattern(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        osg::ref_ptr<osg::Image> gen = twMakeFoamImage();
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(gen.get());
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        tex->setMaxAnisotropy(4.0f);
        g_tex.foamPattern = tex;
        return;
    }
    const int N = 1024;
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(N, N, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t got = std::fread(img->data(), 1, (size_t)N * N * 4, f);
    std::fclose(f);
    if (got != (size_t)N * N * 4)
    {
        OSG_WARN << "[Tidewater] foam pattern truncated: " << got << " bytes" << std::endl;
        return;
    }
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
    tex->setMaxAnisotropy(4.0f);
    g_tex.foamPattern = tex;
}

// The title overlay is the one texture that must NOT be mipmapped or power-of-two rescaled: it is
// 2400x1350, sampled 1:1 against the frame, and any resampling turns 1-pixel rules and small type
// into mush. setResizeNonPowerOfTwoHint(false) is the whole reason this is loaded by hand.
static void twLoadTitleOverlay(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        OSG_WARN << "[Tidewater] title overlay missing: " << path << std::endl;
        return;
    }
    const int W = 2400, Hh = 1350;
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(W, Hh, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t want = (size_t)W * Hh * 4;
    const size_t got = std::fread(img->data(), 1, want, f);
    std::fclose(f);
    if (got != want)
    {
        OSG_WARN << "[Tidewater] title overlay truncated: " << got << " / " << want << std::endl;
        return;
    }
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);
    g_tex.titleOverlay = tex;
    OSG_NOTICE << "[Tidewater] title overlay loaded: " << W << "x" << Hh << std::endl;
}

// The cloud coverage map / weather field / 64^3 base shape are the reference's GPU-generated
// volumes (sky/Clouds.js). Regenerated on the CPU when the baked .raw is absent.
static void twLoadCloudMap(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        twGen::TexResult gen = twGen::generateCloudMap(2048);
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(gen.w, gen.h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        std::memcpy(img->data(), gen.rgba.data(), gen.rgba.size());
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(img.get());
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
        tex->setMaxAnisotropy(4.0f);
        g_tex.cloudMap = tex;
        OSG_NOTICE << "[Tidewater] cloud map generated: " << gen.w << "^2" << std::endl;
        return;
    }
    const int N = 2048;
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(N, N, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t want = (size_t)N * N * 4;
    const size_t got = std::fread(img->data(), 1, want, f);
    std::fclose(f);
    if (got != want)
    {
        OSG_WARN << "[Tidewater] cloud map truncated: " << got << " / " << want << std::endl;
        return;
    }
    // Rows are north-up with +Y increasing, which is also how the shader indexes world XY, so no
    // flip is needed -- the plane is symmetric in Z and the map is sampled in XY only.
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setMaxAnisotropy(4.0f);
    g_tex.cloudMap = tex;
    OSG_NOTICE << "[Tidewater] cloud map loaded: " << N << "^2" << std::endl;
}

// The weather field that decides where a cumulus column exists. 512^2 is baked (bake_weather.py
// writes the reference's 29 km tile) and REPEAT-wrapped so the deck tiles seamlessly; the volume
// march takes one bilinear fetch per sample instead of six Perlin octaves.
static void twLoadCloudWeather(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        // SkyProClouds.js WEATHER_WGSL: mass/detail with the 0.26 coverage bias already baked in,
        // so the range is [0, 0.571] by construction -- no rescaling, the shader's floor is 0.54.
        twGen::TexResult gen = twGen::generateCloudWeather(512);
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(gen.w, gen.h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        std::memcpy(img->data(), gen.rgba.data(), gen.rgba.size());
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(img.get());
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        tex->setMaxAnisotropy(4.0f);
        tex->setUseHardwareMipMapGeneration(true);
        tex->setUnRefImageDataAfterApply(false);
        g_tex.cloudWeather = tex;
        OSG_NOTICE << "[Tidewater] cloud weather generated: " << gen.w << "^2" << std::endl;
        return;
    }
    const int N = 512;
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(N, N, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t want = (size_t)N * N * 4;
    const size_t got = std::fread(img->data(), 1, want, f);
    std::fclose(f);
    if (got != want)
    {
        OSG_WARN << "[Tidewater] cloud weather truncated: " << got << " / " << want << std::endl;
        return;
    }
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
    tex->setMaxAnisotropy(4.0f);
    tex->setUseHardwareMipMapGeneration(true);
    tex->setUnRefImageDataAfterApply(false);
    g_tex.cloudWeather = tex;
    OSG_NOTICE << "[Tidewater] cloud weather loaded: " << N << "^2" << std::endl;
}

// The photoscanned prop atlas and the painted-sign atlas, both baked by round16/tools/bake_props.py
// from the reference's own models/props/ folder. Rows are stored top-down (row 0 = the top of the
// image), which is the GLTF / Poly-Haven convention the source UVs use ("image v runs down"), so
// neither the OBJ UVs nor signs.png's atlas rectangles need a flip.
static bool twLoadRawRGBA(const std::string& path, int w, int h, osg::ref_ptr<osg::Texture2D>& out,
                          bool mips)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    // The props and signs are UV-mapped into the reference's photo atlases, which this build does
    // not ship. Leaving the texture unit empty was worse than no detail at all: GL sampled whatever
    // was last bound on that unit, which printed the shadow/normal map's contents onto the beach
    // shacks as big flat triangles. A neutral, slightly grainy stand-in lets the prop's own albedo
    // show through instead.
    if (!f)
    {
        OSG_WARN << "[Tidewater] missing texture: " << path << " (using a neutral fill)" << std::endl;
        osg::ref_ptr<osg::Image> fill = new osg::Image;
        const int fw = 64;
        fill->allocateImage(fw, fw, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        unsigned int seed = 0x9E3779B9u;
        unsigned char* d = fill->data();
        for (int i = 0; i < fw * fw; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const int n = (int)((seed >> 24) & 15);          // +-7 grey grain
            const int v = 204 + n - 7;
            d[i * 4 + 0] = (unsigned char)v;
            d[i * 4 + 1] = (unsigned char)v;
            d[i * 4 + 2] = (unsigned char)v;
            d[i * 4 + 3] = 255;
        }
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(fill.get());
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        tex->setUnRefImageDataAfterApply(false);
        out = tex;
        return false;
    }
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t want = (size_t)w * h * 4;
    const size_t got = std::fread(img->data(), 1, want, f);
    std::fclose(f);
    if (got != want)
    {
        OSG_WARN << "[Tidewater] short texture: " << path << " " << got << " / " << want << std::endl;
        return false;
    }
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setFilter(osg::Texture::MIN_FILTER, mips ? osg::Texture::LINEAR_MIPMAP_LINEAR
                                                  : osg::Texture::LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    tex->setMaxAnisotropy(4.0f);
    tex->setUseHardwareMipMapGeneration(mips);
    tex->setUnRefImageDataAfterApply(false);
    out = tex;
    OSG_NOTICE << "[Tidewater] " << path << " loaded: " << w << "x" << h << std::endl;
    return true;
}

static void createTextures()
{
    twBuildSand(512);
    twBuildTerrainDetail(512);
    twBuildGrassBlade(64, 256);
    twBuildBark(256);
    twBuildFrond(256);
    twBuildBroadLeaf(256);

    const char* dump = std::getenv("TW_DUMP_TEX");
    if (dump && dump[0] == '1')
    {
        osgDB::writeImageFile(*g_tex.sandAlbedo->getImage(), "D:/OSG/tex_sand_albedo.bmp");
        osgDB::writeImageFile(*g_tex.sandNormal->getImage(), "D:/OSG/tex_sand_normal.bmp");
        osgDB::writeImageFile(*g_tex.sandMacro->getImage(), "D:/OSG/tex_sand_macro.bmp");
        osgDB::writeImageFile(*g_tex.grassBlade->getImage(), "D:/OSG/tex_grass.bmp");
        osgDB::writeImageFile(*g_tex.barkAlbedo->getImage(), "D:/OSG/tex_bark_albedo.bmp");
        osgDB::writeImageFile(*g_tex.barkNormal->getImage(), "D:/OSG/tex_bark_normal.bmp");
        osgDB::writeImageFile(*g_tex.frondAlbedo->getImage(), "D:/OSG/tex_frond.bmp");
        OSG_NOTICE << "[Tidewater] Texture maps written to D:/OSG/tex_*.bmp" << std::endl;
    }
    OSG_NOTICE << "[Tidewater] Procedural texture maps generated." << std::endl;
}

// Attach the sand maps to a ground material.
static void applySandTextures(osg::StateSet* ss)
{
    ss->addUniform(new osg::Uniform("sandAlbedo", TU_SAND_ALBEDO));
    ss->addUniform(new osg::Uniform("sandNormal", TU_SAND_NORMAL));
    ss->addUniform(new osg::Uniform("sandMacro", TU_SAND_MACRO));
    ss->setTextureAttributeAndModes(TU_SAND_ALBEDO, g_tex.sandAlbedo.get(),
                                    osg::StateAttribute::ON);
    ss->setTextureAttributeAndModes(TU_SAND_NORMAL, g_tex.sandNormal.get(),
                                    osg::StateAttribute::ON);
    ss->setTextureAttributeAndModes(TU_SAND_MACRO, g_tex.sandMacro.get(),
                                    osg::StateAttribute::ON);
    // P0-A: the per-pixel sand material reads the reference's shared detail map instead of the
    // 4 m tile. The old maps stay bound for the debug/fallback paths (and other materials that
    // still ask for them); the sand layer itself no longer samples them.
    if (g_tex.terrainDetail.valid())
    {
        ss->addUniform(new osg::Uniform("terrainDetail", TU_TERRAIN_DETAIL));
        ss->setTextureAttributeAndModes(TU_TERRAIN_DETAIL, g_tex.terrainDetail.get(),
                                        osg::StateAttribute::ON);
    }
    // P0-B: the stranded foam lace / bubble residue on the sand uses the reference's foam pattern
    // (ocean/FoamTexture.js: R rafts/holes, G bubbles, B mottle, A streaks) rather than the sand
    // albedo's R/G channels.
    {
        osg::Texture2D* foam = g_tex.foamPattern.valid() ? g_tex.foamPattern.get()
                                                        : g_tex.sandAlbedo.get();
        ss->addUniform(new osg::Uniform("terrainFoam", TU_TERRAIN_FOAM));
        ss->setTextureAttributeAndModes(TU_TERRAIN_FOAM, foam, osg::StateAttribute::ON);
    }
}

#endif
