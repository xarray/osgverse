// Island vegetation: the reference project's scatter records (veg_data.inc) turned into geometry.
//
// Two shader paths, because the plants fall into two families:
//   * the palm path (palm.vert/palm.frag, already in the scene): trunks, pinnate fronds, broad
//     leaves -- palms, bananas, monsteras, heliconias, ferns and young palms. Material id rides on
//     the texture coordinate's z: 0 bark, 1 frond, 2 broad leaf.
//   * the canopy path (canopy.vert/canopy.frag): leaf-cluster cards for trees and shrubs, lit and
//     tinted from the reference's own canopy tone table.
//
// Everything is merged per 64 m tile and per path, so the frustum culls whole swathes of hillside
// instead of submitting one draw call per plant, and the state changes stay in the tens.
#ifndef TW_VEGETATION_INC
#define TW_VEGETATION_INC

#include "gen/tw_gen_leaf.h"

#include <map>
#include <unordered_map>
#include <algorithm>

namespace twVeg
{

static const float TILE = 64.0f;
static const int LEAF_ATLAS = 1024;

// ---------------------------------------------------------------------------- small helpers
static inline float twSat(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

// sRGB hex -> linear colour, exactly the reference's C() (VegNodes.js). The old version returned
// the sRGB numbers as linear values, which crushed every green (0x72 / 255 = 0.447 instead of
// 0.166 linear) and was half the reason the ferns read as black patches.
static inline osg::Vec3 hexColor(unsigned hex)
{
    float c[3] = { ((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f };
    for (int i = 0; i < 3; ++i)
        c[i] = (c[i] < 0.04045f) ? c[i] * 0.0773993808f
             : std::pow(c[i] * 0.9478672986f + 0.0521327014f, 2.4f);
    return osg::Vec3(c[0], c[1], c[2]);
}

static inline osg::Vec3 lerp3(const osg::Vec3& a, const osg::Vec3& b, float t)
{
    return a + (b - a) * twSat(t);
}

// xorshift32: the records only carry a float seed, and every jitter below has to be reproducible
// for a given plant or the crowns change shape every launch.
struct Rng
{
    unsigned s;
    explicit Rng(float seed) { s = (unsigned)(*(unsigned*)&seed) | 1u; }
    float next()
    {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return (s & 0x00ffffff) / 16777216.0f;
    }
    float range(float a, float b) { return a + (b - a) * next(); }
};

// ---------------------------------------------------------------------------- tile bookkeeping
struct Tiles
{
    std::map<long long, MeshBuilder*> map;

    MeshBuilder* at(float x, float y)
    {
        long long ix = (long long)std::floor(x / TILE), iy = (long long)std::floor(y / TILE);
        long long key = (ix + 1024) * 8192 + (iy + 1024);
        std::map<long long, MeshBuilder*>::iterator it = map.find(key);
        if (it != map.end()) return it->second;
        MeshBuilder* m = new MeshBuilder;
        map[key] = m;
        return m;
    }
};

// Reference broadleaf understory geometry (banana / monstera / elephant ear / heliconia /
// strelitzia) and the low-poly far palm (PlantGeometry.buildPalmFar). Included here because it
// fills the same per-tile MeshBuilders and shares the palm shader path.
#include "broadleaf.inc"

// ---------------------------------------------------------------------------- leaf atlas
static osg::ref_ptr<osg::Texture2D> g_leafAtlas;

static bool loadLeafAtlas(const std::string& path)
{
    // The atlas is a procedural card bake in the reference (LeafTextures.js: a leaf-rosette SDF
    // evaluated per pixel). When the baked .raw is absent the same expression is evaluated here,
    // so the trees keep their leaf cutout instead of rendering as black cards.
    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(LEAF_ATLAS, LEAF_ATLAS, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    const size_t want = (size_t)LEAF_ATLAS * LEAF_ATLAS * 4;
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp)
    {
        std::vector<unsigned char> gen = twGen::generateLeafAtlas(LEAF_ATLAS);
        if (gen.size() != want) { OSG_WARN << "[Tidewater] leaf atlas generation failed" << std::endl; return false; }
        std::memcpy(img->data(), gen.data(), want);
        OSG_NOTICE << "[Tidewater] leaf atlas generated from code: " << LEAF_ATLAS << "^2" << std::endl;
    }
    else
    {
        if (fread(img->data(), 1, want, fp) != want)
        {
            fclose(fp);
            OSG_WARN << "[Tidewater] leaf atlas is short" << std::endl;
            return false;
        }
        fclose(fp);
    }
    // The bake writes tile 0 in the first rows; the shader addresses tiles by (col, row) with row 0
    // first, which is what a bottom-left origin image does not give us, so flip once here.
    img->flipVertical();

    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
    tex->setImage(img.get());
    tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
    tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    tex->setUseHardwareMipMapGeneration(true);
    tex->setMaxAnisotropy(4.0f);
    tex->setResizeNonPowerOfTwoHint(false);
    g_leafAtlas = tex;
    OSG_NOTICE << "[Tidewater] leaf atlas " << LEAF_ATLAS << "^2 loaded" << std::endl;
    return true;
}

// ---------------------------------------------------------------------------- fern state
static osg::ref_ptr<osg::Program> g_fernProgram;

static osg::StateSet* fernState()
{
    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    if (g_fernProgram.valid())
        ss->setAttributeAndModes(g_fernProgram.get(), osg::StateAttribute::ON);
    applyCommonUniforms(ss.get());
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
    return ss.release();
}

// ---------------------------------------------------------------------------- leaf cards
// One quad, facing `normal`, centred at `centre`. The normal is written as the card's outward
// direction from the crown centre, not its surface normal: crown lighting then follows the volume
// the cards stand in and the individual quads never catch a hard highlight.
static void addCard(MeshBuilder& mesh, const osg::Vec3& centre, const osg::Vec3& normal,
                    float hw, float hh, const osg::Vec4& tint, float tile, bool mirror)
{
    osg::Vec3 n = normal;
    if (n.length2() < 1e-6f) n = osg::Vec3(0.0f, 0.0f, 1.0f);
    n.normalize();
    osg::Vec3 right = n ^ osg::Vec3(0.0f, 0.0f, 1.0f);
    if (right.length2() < 1e-4f) right = osg::Vec3(1.0f, 0.0f, 0.0f);
    right.normalize();
    osg::Vec3 up = right ^ n;
    up.normalize();

    osg::Vec3 c0 = centre - right * hw - up * hh;
    osg::Vec3 c1 = centre + right * hw - up * hh;
    osg::Vec3 c2 = centre - right * hw + up * hh;
    osg::Vec3 c3 = centre + right * hw + up * hh;
    // Mirroring the atlas lookup is free and halves the "same card twice" read.
    const float u0 = mirror ? 1.0f : 0.0f, u1 = mirror ? 0.0f : 1.0f;
    int a = mesh.addVertex(c0, n, tint, osg::Vec3(u0, 0.0f, tile));
    int b = mesh.addVertex(c1, n, tint, osg::Vec3(u1, 0.0f, tile));
    int c = mesh.addVertex(c2, n, tint, osg::Vec3(u0, 1.0f, tile));
    int d = mesh.addVertex(c3, n, tint, osg::Vec3(u1, 1.0f, tile));
    mesh.addQuad(a, b, c, d);
}

// ---------------------------------------------------------------------------- tree / shrub
// A broadleaf crown: a shell of cards on an ellipsoid. The reference builds its near canopy out of
// lobe meshes with the leaf atlas projected onto them; a card shell reads the same at the
// distances this island is ever seen from and costs a tenth of the triangles.
static void addCrown(MeshBuilder& mesh, const osg::Vec3& base, float H, float R,
                     int cards, float tileA, float tileB, float cr, Rng& rng)
{
    const osg::Vec3 centre(base.x(), base.y(), base.z() + H * 0.62f);
    const float rx = R, rz = H * 0.42f;
    for (int i = 0; i < cards; ++i)
    {
        // Fibonacci sphere with an upward bias: crowns are open underneath, and cards hanging
        // below the lowest branches only cost fill.
        float k = (i + 0.5f) / cards;
        float z = -0.86f + 1.86f * k;
        z = std::max(-1.0f, std::min(1.0f, z));
        float rr = std::sqrt(std::max(0.0f, 1.0f - z * z));
        float th = 2.399963f * i + cr * 6.2832f;
        osg::Vec3 dir(std::cos(th) * rr, std::sin(th) * rr, z);

        osg::Vec3 cardCentre = centre + osg::Vec3(dir.x() * rx * 0.52f, dir.y() * rx * 0.52f,
                                                  dir.z() * rz * 0.52f);
        float size = R * rng.range(0.60f, 0.82f);
        // Interior cards are darker (the reference's t0/t1), the outer and upper ones lighter
        // (t2): that gradient is most of what makes a canopy read as lit rather than as paint.
        float up = twSat((cardCentre.z() - base.z()) / std::max(1.0f, H));
        osg::Vec3 col = lerp3(hexColor(0x3A5A24), hexColor(0x7E9442), twSat(up * 0.85f + cr * 0.25f));
        if (rng.next() < 0.22f) col = lerp3(col, hexColor(0x4A6646), 0.55f); // bluish seedling
        col = col * rng.range(0.88f, 1.10f);
        float hNorm = twSat(up);
        float tile = (rng.next() < 0.55f) ? tileA : tileB;
        addCard(mesh, cardCentre, dir, size, size, osg::Vec4(col, hNorm), tile, rng.next() < 0.5f);

        // One card alone is a decal; a partner at 90 degrees gives the crown depth when the eye
        // moves and keeps the silhouette from collapsing edge-on.
        if (i < cards / 2)
        {
            osg::Vec3 side = dir ^ osg::Vec3(0.0f, 0.0f, 1.0f);
            if (side.length2() < 1e-4f) side = osg::Vec3(1.0f, 0.0f, 0.0f);
            side.normalize();
            osg::Vec3 nd = (dir + side * 0.9f);
            nd.normalize();
            osg::Vec3 cc = centre + osg::Vec3(nd.x() * rx * 0.44f, nd.y() * rx * 0.44f,
                                              nd.z() * rz * 0.44f);
            addCard(mesh, cc, nd, size * 0.9f, size * 0.9f,
                    osg::Vec4(col * 0.92f, hNorm), tile, rng.next() < 0.5f);
        }
    }
}

// A trunk: four sides, two bands, tapering. 16 triangles is all a trunk needs here -- the crowns
// above it are what the eye reads, and in a closed canopy most of these are never visible at all.
static void addTreeTrunk(MeshBuilder& mesh, const osg::Vec3& base, float H, float radius,
                         Rng& rng)
{
    const int sides = 4;
    const float top = H * 0.66f;
    osg::Vec3 tint(0.255f, 0.225f, 0.180f);
    std::vector<int> prev;
    for (int s = 0; s < 3; ++s)
    {
        float t = s / 2.0f;
        float r = radius * (1.0f - 0.52f * t);
        osg::Vec3 c = base + osg::Vec3(0.0f, 0.0f, -0.3f + (top + 0.3f) * t);
        std::vector<int> ring;
        for (int k = 0; k < sides; ++k)
        {
            float a = 2.0f * (float)M_PI * (k + 0.5f) / sides;
            osg::Vec3 n(std::cos(a), std::sin(a), 0.0f);
            osg::Vec3 col = tint * (0.85f + 0.35f * rng.next());
            ring.push_back(mesh.addVertex(c + n * r, n, osg::Vec4(col, 0.06f + 0.5f * t),
                                          osg::Vec3((float)k / sides, t * top * 0.5f, 0.0f)));
        }
        if (s > 0)
            for (int k = 0; k < sides; ++k)
                mesh.addQuad(prev[k], prev[(k + 1) % sides], ring[k], ring[(k + 1) % sides]);
        prev = ring;
    }
}

// ---------------------------------------------------------------------------- builders
static void buildPalm(const twVegData::Rec& r, Tiles& tiles)
{
    Rng rng(r.seed * 977.0f + 13.0f);
    std::mt19937 urng((unsigned)(r.seed * 16777216.0f));
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    float H = std::max(3.0f, r.H);
    float lean = std::min(1.0f, std::max(0.0f, r.l));
    float cx = std::cos(r.la) * lean * H * 1.1f;
    float cy = std::sin(r.la) * lean * H * 1.1f;
    MeshBuilder& mesh = *tiles.at(r.x, r.y);
    addPalmTree(mesh, osg::Vec3(r.x, r.y, r.z), H, cx, cy, urng, uni);
    // Palm impostor LOD (impostor.inc): the billboard pass needs every palm's base, real height
    // and one of the four captured variants. This list used to stay empty (g_palms was never
    // filled), so the whole impostor rig ran and no billboard was ever built.
    PalmInstance pi;
    pi.base = osg::Vec3(r.x, r.y, r.z);
    pi.height = H;
    pi.variant = (int)(r.seed * 4.0f) & 3;
    g_palms.push_back(pi);
    (void)rng;
}

// Ferns: the reference's PlantGeometry.buildFern. One shared 9-frond geometry (every fern
// instance is that mesh, scaled by s and yawed; the reference never varies the frond layout), each
// frond a two-wing pinnate grid (segs 4, cross 1, rachis bend 1.3 + 0.8a, length 0.75-1.25 m * s)
// whose rounded pinnae are cut out by the reference's fern mask in fern.frag. The old path drew
// three 0.5 m leaf-cluster cards per fern: a flat dark patch that also cast a square shadow.
//
// Only ferns within the reference's understory query radius (UNDER_FERN_FADE[1] + 8 = 66 m) of
// the start camera are built -- the reference's InstanceLOD only loads near ferns, and the
// vertex shader shrinks them onto their base over UNDER_FERN_FADE [42, 58] m. 44 551 ferns at
// 144 tris each would be 6.4 M triangles; the near query is what makes the reference's fern
// layer affordable, and 273 ferns stand within 66 m of the forest review camera.
struct FernVert
{
    float x, y, z;       // local reference frame: x east, y up, z south
    float nx, ny, nz;    // local normal (grid normal oriented to the frond's upper side)
    float s, t;          // frond coordinates: along the rachis, across the leaflet
    float fseed;         // per-frond seed
};
struct FernTemplate
{
    std::vector<FernVert> v;
    std::vector<unsigned int> idx;
};
static FernTemplate g_fernTemplate;
static bool g_fernTemplateReady = false;

static inline float fernSmooth(float a, float b, float x)
{
    float t = std::max(0.0f, std::min(1.0f, (x - a) / (b - a)));
    return t * t * (3.0f - 2.0f * t);
}

// Reference PlantGeometry.addFrond for the fern: origin (0, 0.05, 0), segs 4, cross 1, bendPow 1.2,
// leafLen(s) = 0.2 Lf (smooth(0.02,0.2,s) (1 - 0.8 smooth(0.35,1,s))), leafAngle 1.35,
// droop(s) = 0.12 + 0.2 s, curl 0.08, minWidth 0.012.
static void addFernFrond(FernTemplate& out, float azimuth, float elevation, float bend,
                         float twist, float length, float fseed)
{
    const int segs = 4, cross = 1;
    const osg::Vec3 up(0.0f, 1.0f, 0.0f);
    std::vector<osg::Vec3> pts;
    pts.reserve((size_t)segs + 1);
    osg::Vec3 p(0.0f, 0.05f, 0.0f);
    for (int k = 0; k <= segs; ++k)
    {
        pts.push_back(p);
        const float sm = (k + 0.5f) / (float)segs;
        const float el = elevation - bend * std::pow(sm, 1.2f);
        const float az = azimuth + twist * sm;
        osg::Vec3 dir(std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az));
        p += dir * (length / (float)segs);
    }
    const osg::Vec3 azPerp(-std::sin(azimuth), 0.0f, std::cos(azimuth));
    for (int wing = 0; wing < 2; ++wing)
    {
        const float sigma = (wing == 0) ? -1.0f : 1.0f;
        std::vector<std::vector<osg::Vec3> > grid((size_t)segs + 1);
        std::vector<std::vector<osg::Vec3> > gnrm((size_t)segs + 1);
        std::vector<osg::Vec3> nupv((size_t)segs + 1);
        for (int k = 0; k <= segs; ++k)
        {
            const float s = k / (float)segs;
            osg::Vec3 T = pts[(size_t)std::min(segs, k + 1)] - pts[(size_t)std::max(0, k - 1)];
            T.normalize();
            osg::Vec3 S = T ^ up;
            if (S.length2() < 0.04f) S = azPerp;
            S.normalize();
            osg::Vec3 Nup = S ^ T;
            Nup.normalize();
            const float Ll = std::max(0.2f * length
                                      * (fernSmooth(0.02f, 0.2f, s)
                                         * (1.0f - 0.8f * fernSmooth(0.35f, 1.0f, s))), 0.012f);
            const float al = 1.35f;
            const float be = 0.12f + 0.2f * s;
            osg::Vec3 side = S * (sigma * std::cos(be)) - Nup * std::sin(be);
            osg::Vec3 ld = T * std::cos(al) + side * std::sin(al);
            ld.normalize();
            grid[(size_t)k].resize((size_t)cross + 1);
            gnrm[(size_t)k].resize((size_t)cross + 1);
            nupv[(size_t)k] = Nup;
            for (int j = 0; j <= cross; ++j)
            {
                const float t = j / (float)cross;
                grid[(size_t)k][(size_t)j] = pts[(size_t)k] + ld * (Ll * t) - Nup * (Ll * 0.08f * t * t);
            }
        }
        // Per-vertex normals from the finished grid (the neighbours k+-1 are all filled by now;
        // computing them inside the loop above read grid[k+1] before it existed), oriented to the
        // frond's upper side.
        for (int k = 0; k <= segs; ++k)
            for (int j = 0; j <= cross; ++j)
            {
                const int ka = std::max(0, k - 1), kb = std::min(segs, k + 1);
                const int ja = std::max(0, j - 1), jb = std::min(cross, j + 1);
                osg::Vec3 v1 = grid[(size_t)kb][(size_t)j] - grid[(size_t)ka][(size_t)j];
                osg::Vec3 v2 = grid[(size_t)k][(size_t)jb] - grid[(size_t)k][(size_t)ja];
                osg::Vec3 n = v1 ^ v2;
                if (n.length2() < 1e-12f) n = nupv[(size_t)k];
                n.normalize();
                if (n * nupv[(size_t)k] < 0.0f) n = -n;
                gnrm[(size_t)k][(size_t)j] = n;
            }
        const unsigned int base = (unsigned int)out.v.size();
        for (int k = 0; k <= segs; ++k)
            for (int j = 0; j <= cross; ++j)
            {
                FernVert v;
                const osg::Vec3& q = grid[(size_t)k][(size_t)j];
                const osg::Vec3& n = gnrm[(size_t)k][(size_t)j];
                v.x = q.x(); v.y = q.y(); v.z = q.z();
                v.nx = n.x(); v.ny = n.y(); v.nz = n.z();
                v.s = k / (float)segs;
                v.t = j / (float)cross;
                v.fseed = fseed;
                out.v.push_back(v);
            }
        // Reference winding: quad(a,d,c,b) for sigma>0, quad(a,b,c,d) otherwise. The port mirrors
        // local x when it places the plant (twWorldX = -x), which reverses the winding, so the
        // triangles are emitted reversed to keep the upper side the front face (fern.frag tints
        // the underside with the reference's duller (0.74, 0.8, 0.84)).
        for (int k = 0; k < segs; ++k)
            for (int j = 0; j < cross; ++j)
            {
                const unsigned int a = base + (unsigned int)(k * (cross + 1) + j);
                const unsigned int b = base + (unsigned int)((k + 1) * (cross + 1) + j);
                const unsigned int c = base + (unsigned int)((k + 1) * (cross + 1) + j + 1);
                const unsigned int d = base + (unsigned int)(k * (cross + 1) + j + 1);
                if (sigma > 0.0f)
                {
                    out.idx.push_back(a); out.idx.push_back(c); out.idx.push_back(d);
                    out.idx.push_back(c); out.idx.push_back(b); out.idx.push_back(d);
                }
                else
                {
                    out.idx.push_back(a); out.idx.push_back(c); out.idx.push_back(b);
                    out.idx.push_back(c); out.idx.push_back(d); out.idx.push_back(b);
                }
            }
    }
}

// Reference buildFern(3): 9 fronds in a golden-angle spiral, origin at 0.05 m, a = 0..1 young to
// old: length (0.75 + 0.5a)(0.85 + 0.3 rand), elevation 1.3 - 0.55a, bend 1.3 + 0.8a, twist.
static void buildFernTemplate()
{
    if (g_fernTemplateReady) return;
    g_fernTemplateReady = true;
    // mulberry32(3), the reference's Noise.mulberry32
    unsigned int st = 3u;
    auto rnd = [&st]() -> float
    {
        st += 0x6D2B79F5u;
        unsigned int t = st;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return (float)((t ^ (t >> 14)) & 0xffffffffu) / 4294967296.0f;
    };
    const int n = 9;
    for (int i = 0; i < n; ++i)
    {
        const float a = i / (float)(n - 1);
        const float az = i * 2.39996f + rnd() * 0.5f;
        const float Lf = (0.75f + 0.5f * a) * (0.85f + 0.3f * rnd());
        const float elev = 1.3f - 0.55f * a + (rnd() - 0.5f) * 0.2f;
        const float bend = 1.3f + 0.8f * a;
        const float twist = (rnd() - 0.5f) * 0.5f;
        const float fseed = rnd();
        (void)rnd();                                   // phase: packed as fract(fseed * 7.31) in the shader
        addFernFrond(g_fernTemplate, az, elev, bend, twist, Lf, fseed);
    }
    OSG_NOTICE << "[Tidewater] fern template: 9 fronds, " << g_fernTemplate.v.size() << " verts, "
               << g_fernTemplate.idx.size() / 3 << " tris" << std::endl;
}

// Transform the shared 9-frond template onto one record. Reference instance: yaw about the
// vertical (records carry the mirrored yaw), scale s; local x is mirrored because twWorldX = -x.
// Vertex attributes for fern.vert: colour = (root xyz, plant scale), uv = (s, t, fseed).
static void buildFern(const twVegData::Rec& r, Tiles& tiles)
{
    buildFernTemplate();
    // Reference InstanceLOD understory query: qr = UNDER_FERN_FADE[1] + 8 = 66 m from the camera.
    const float ddx = r.x - g_grassFocus.x(), ddy = r.y - g_grassFocus.y();
    if (ddx * ddx + ddy * ddy > 66.0f * 66.0f) return;
    MeshBuilder& mesh = *tiles.at(r.x, r.y);
    const float s = std::max(0.5f, r.s);
    const float sy = (r.sy > 0.05f) ? r.sy : 1.0f;
    const float cy = std::cos(r.yaw), sn = std::sin(r.yaw);
    const osg::Vec4 root(r.x, r.y, r.z, s);
    // several ferns share one tile mesh: the template indices are local to this plant
    const unsigned int vbase = (unsigned int)mesh.vertices->size();
    for (size_t i = 0; i < g_fernTemplate.v.size(); ++i)
    {
        const FernVert& v = g_fernTemplate.v[i];
        const float lx = -v.x * s, ly = v.y * s * sy, lz = v.z * s;
        const osg::Vec3 P(r.x + lx * cy + lz * sn, r.y - lx * sn + lz * cy, r.z + ly);
        const float nx = -v.nx, ny = v.ny, nz = v.nz;
        osg::Vec3 N(nx * cy + nz * sn, -nx * sn + nz * cy, ny);
        N.normalize();
        mesh.addVertex(P, N, root, osg::Vec3(v.s, v.t, v.fseed));
    }
    for (size_t i = 0; i < g_fernTemplate.idx.size(); ++i)
        mesh.indices->push_back(vbase + g_fernTemplate.idx[i]);
}

static void buildYoungPalm(const twVegData::Rec& r, Tiles& tiles)
{
    MeshBuilder& mesh = *tiles.at(r.x, r.y);
    Rng rng(r.seed * 733.0f + 3.0f);
    const float s = std::max(0.5f, r.s);
    osg::Vec3 base(r.x, r.y, r.z);
    // Reference buildYoungPalm: 8 young fronds in a spiral on a short stem, no trunk. Crown at
    // H = 0.35*s with the fronds attached between 0.1*s and -0.05*s around it.
    const int fronds = 8;
    for (int i = 0; i < fronds; ++i)
    {
        const float a = i / (float)(fronds - 1);
        const float az = i * 2.39996f + rng.range(-0.2f, 0.2f);
        const float Lf = (1.7f + 0.9f * a) * (0.85f + 0.3f * rng.next()) * s;
        const float elev = 1.35f - 0.8f * a + rng.range(-0.1f, 0.1f);
        const float bend = 0.6f + 0.7f * a;
        const float twist = rng.range(-0.15f, 0.15f);
        const float age = a * 0.4f;
        const float fseed = rng.next();
        const osg::Vec3 origin = base + osg::Vec3(0.0f, 0.0f, (0.35f + 0.10f - 0.15f * a) * s);
        addPinnateFrond(mesh, origin, az, elev, bend, 1.4f, twist, 0.0f, Lf, 5, 1,
                        0.21f, 0.04f, 0.25f, 0.30f, 1.0f, 0.6f, 1.0f, 0.6f,
                        0.25f + 0.4f * age, 0.2f, 0.15f, 0.03f, age, fseed, 0.21f * Lf * 0.8f);
    }
}

static void buildBroadleaf(const twVegData::Rec& r, Tiles& tiles, float lengthScale,
                           int blades)
{
    MeshBuilder& mesh = *tiles.at(r.x, r.y);
    Rng rng(r.seed * 941.0f + 5.0f);
    std::mt19937 urng((unsigned)(r.seed * 16777216.0f) + 23u);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    const float s = std::max(0.5f, r.s);
    osg::Vec3 base(r.x, r.y, r.z);
    for (int i = 0; i < blades; ++i)
    {
        float a = 6.2832f * i / blades + rng.range(-0.5f, 0.5f);
        float len = lengthScale * s * rng.range(0.80f, 1.15f);
        float w = len * 0.30f;
        addBroadLeaf(mesh, base + osg::Vec3(0.0f, 0.0f, 0.05f), a, len, w,
                     len * rng.range(0.22f, 0.40f), urng, uni);
    }
}

// ---------------------------------------------------------------------------- assemble
// M1 alpha-cutout shadow casters: shadow twins of the palm/broadleaf and fern geometry. The twins
// share the visible Geometry arrays (only the Geode StateSet differs: shadow_alpha program), so
// nothing is duplicated in memory; main adds them to the shadow cascades only, never to the scene.
// Reference Vegetation.js:157-201: palm, banana, monstera and broadleaf castShadow:true; the
// understory (young palms + ferns, Vegetation.js:174) castShadow:false. The fern twin therefore
// stays opt-in (TW_FERNSHADOW=1) and is off by default, matching the reference.
static osg::ref_ptr<osg::Group> g_palmShadow, g_fernShadow;
static osg::Node* shadowNode() { return g_palmShadow.get(); }
static osg::Node* fernShadowNode() { return g_fernShadow.get(); }

// Ferns are built as their own non-casting group: the reference's understory is castShadow:false
// (Vegetation.js:174), loads only the near ferns within 66 m, and fades them out over
// UNDER_FERN_FADE [42, 58] m (VegNodes.js:55). The old fern cards lived in the palm mesh and cast
// square shadows across the forest floor.
static osg::Node* buildFerns()
{
    g_fernProgram = createProgram("fern.vert", "fern.frag");
    if (!g_fernProgram.valid())
        OSG_WARN << "[Tidewater] fern shaders missing; ferns skipped" << std::endl;

    Tiles tiles;
    size_t built = 0;
    for (size_t i = 0; i < twVegData::recs[twVegData::FERN].size(); ++i)
    {
        const twVegData::Rec& r = twVegData::recs[twVegData::FERN][i];
        const float dx = r.x - g_grassFocus.x(), dy = r.y - g_grassFocus.y();
        if (dx * dx + dy * dy > 66.0f * 66.0f) continue;
        buildFern(r, tiles);
        ++built;
    }

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_Ferns");
    osg::ref_ptr<osg::StateSet> ss = fernState();
    // M1: fern shadow twin is opt-in (TW_FERNSHADOW=1). The reference understory (ferns + young
    // palms, Vegetation.js:174) is castShadow:false, so the default keeps ferns out of the
    // shadow maps; the mask is implemented so the layer can be A/B'd against the reference.
    osg::ref_ptr<osg::StateSet> fernShadowSS;
    if (std::getenv("TW_FERNSHADOW"))
    {
        const char* asEnv = std::getenv("TW_ALPHASHADOW");
        if (!(asEnv && asEnv[0] == '0')) fernShadowSS = createShadowAlphaStateSet(2, NULL, NULL, NULL);
        if (fernShadowSS.valid()) g_fernShadow = new osg::Group;
    }
    if (g_fernShadow.valid()) g_fernShadow->setName("Tidewater_FernShadowCasters");
    size_t verts = 0, tris = 0;
    for (std::map<long long, MeshBuilder*>::iterator it = tiles.map.begin();
         it != tiles.map.end(); ++it)
    {
        osg::Geometry* geom = it->second->finish();
        if (!geom) continue;
        verts += it->second->vertices->size();
        tris += it->second->indices->size() / 3;
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("Tidewater_FernTile");
        geode->addDrawable(geom);
        if (ss.valid()) geode->setStateSet(ss.get());
        group->addChild(geode.get());
        if (g_fernShadow.valid() && fernShadowSS.valid())
        {
            osg::ref_ptr<osg::Geode> sh = new osg::Geode;
            sh->setName("Tidewater_FernShadow");
            sh->addDrawable(geom);
            sh->setStateSet(fernShadowSS.get());
            g_fernShadow->addChild(sh.get());
        }
    }
    OSG_NOTICE << "[Tidewater] Ferns: " << built << " frond plants (9 fronds each) in "
               << tiles.map.size() << " tiles, " << verts << " verts, " << tris << " tris"
               << " (near query 66 m, fade 42-58 m; no shadow casting)" << std::endl;
    return group.release();
}

// Palms, young palms and broadleaf herbs: the reference leaf material (palm.vert / palm.frag).
// (Ferns are built separately by buildFerns; trees/shrubs are canopy.inc.)
static osg::Node* build()
{
    // Nothing is planted by hand here any more: round12/data/veg.json (exported from the
    // running reference, see tools/veg_to_raw.py) carries its full scatter -- 233 palms,
    // 12745 trees, 44548 ferns -- through twVegData::load. The old hand-planted strip put
    // sixteen palms and a band of ornamental herbs across the middle of the beach, where
    // the reference has exactly one palm (72.0, -92.7, behind the start camera).

    Tiles palmTiles;
    // forest8 diagnostic only: layer isolation for same-exe A/B (never set in normal runs).
    const char* vpEnv = std::getenv("TW_VEGPALM");
    const bool noPalm = vpEnv && vpEnv[0] == '0';
    const char* vyEnv = std::getenv("TW_VEGYOUNG");
    const bool noYoung = vyEnv && vyEnv[0] == '0';
    // Reference Vegetation.js: young palms are understory -> castShadow:false. The shipped port
    // put them in the same tile mesh as the palms and therefore in the palm alpha-shadow twins.
    // TW_YOUNGNOSHADOW=1 separates them (A/B; default off keeps the old behaviour).
    const char* ynsEnv = std::getenv("TW_YOUNGNOSHADOW");
    const bool youngNoShadow = ynsEnv && ynsEnv[0] == '1';
    Tiles youngTiles;
    Tiles& youngDst = youngNoShadow ? youngTiles : palmTiles;
    for (size_t i = 0; i < twVegData::recs[twVegData::PALM].size() && !noPalm; ++i)
        buildPalm(twVegData::recs[twVegData::PALM][i], palmTiles);
    for (size_t i = 0; i < twVegData::recs[twVegData::YOUNG].size() && !noPalm && !noYoung; ++i)
        buildYoungPalm(twVegData::recs[twVegData::YOUNG][i], youngDst);
    // M1 Wave 5: reference broadleaf geometry (real pseudostems / petioles / blades / bracts /
    // flowers, tears + slits cut in palm.frag, BROAD_FADE 85-105 / BANANA_FADE 100-120).
    // TW_BROADLEAF=0 restores the old broad-leaf strips (material id 2) for an A/B.
    const char* blEnv = std::getenv("TW_BROADLEAF");
    const char* vbEnv = std::getenv("TW_VEGBROAD");
    const bool noBroad = vbEnv && vbEnv[0] == '0';
    const bool refBroad = !(blEnv && blEnv[0] == '0') && !noBroad;
    if (refBroad)
    {
        twBroad::Stats bst = twBroad::buildAll(palmTiles);
        OSG_NOTICE << "[Tidewater] Broadleaf: banana " << bst.built[0] << "/" << bst.total[0]
                   << ", monstera " << bst.built[1] << "/" << bst.total[1]
                   << ", elephant " << bst.built[2] << "/" << bst.total[2]
                   << ", heliconia " << bst.built[3] << "/" << bst.total[3]
                   << ", strelitzia " << bst.built[4] << "/" << bst.total[4]
                   << " built (near query 130/115 m; fades 100-120 / 85-105 m), "
                   << bst.verts << " verts, " << bst.tris << " tris (reference builders)" << std::endl;
    }
    else if (!noBroad)
    {
        for (size_t i = 0; i < twVegData::recs[twVegData::BANANA].size(); ++i)
            buildBroadleaf(twVegData::recs[twVegData::BANANA][i], palmTiles, 1.90f, 12);
        for (size_t i = 0; i < twVegData::recs[twVegData::MONSTERA].size(); ++i)
            buildBroadleaf(twVegData::recs[twVegData::MONSTERA][i], palmTiles, 1.00f, 6);
        for (size_t i = 0; i < twVegData::recs[twVegData::ELEPHANT].size(); ++i)
            buildBroadleaf(twVegData::recs[twVegData::ELEPHANT][i], palmTiles, 1.25f, 6);
        for (size_t i = 0; i < twVegData::recs[twVegData::HELICONIA].size(); ++i)
            buildBroadleaf(twVegData::recs[twVegData::HELICONIA][i], palmTiles, 1.05f, 5);
        for (size_t i = 0; i < twVegData::recs[twVegData::STRELITZIA].size(); ++i)
            buildBroadleaf(twVegData::recs[twVegData::STRELITZIA][i], palmTiles, 0.90f, 4);
        OSG_NOTICE << "[Tidewater] Broadleaf: TW_BROADLEAF=0, old strips (material id 2, no fade)"
                   << std::endl;
    }

    // M1 Wave 5: palm far LOD (reference buildPalmFar + PALM_NEAR 120 / CANOPY_FAR 2600-2800).
    // A low-poly copy of every palm (5-ring stem, same crown minus 4 fronds, segs 3 / cross 1,
    // material ids 12/13) is built alongside the near mesh; palm.vert/frag mutually dither the
    // two over 112-128 m. TW_PALMFAR=0 restores the old full-detail-for-everything behaviour.
    // (With TW_BILLBOARDS=1 the billboard rig owns the far distance, so the far mesh stays off.)
    const char* pfEnv = std::getenv("TW_PALMFAR");
    const bool bill = tw_tune::g_v.billboards;
    const bool wantFar = !(pfEnv && pfEnv[0] == '0') && !bill;
    Tiles farTiles;
    if (wantFar && !noPalm)
        for (size_t i = 0; i < twVegData::recs[twVegData::PALM].size(); ++i)
            twBroad::buildPalmFar(twVegData::recs[twVegData::PALM][i], farTiles);

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_Vegetation");

    osg::ref_ptr<osg::StateSet> palmSS;
    if (g_palmProgram.valid())
    {
        palmSS = new osg::StateSet;
        applyFoliageStates(palmSS.get(), wantFar ? 1.0f : 0.0f);
        // Palm impostor LOD: the merged palm mesh dissolves into the billboard atlas over the last
        // 22 % of the switch distance (impostor.inc). With TW_BILLBOARDS off the mesh never
        // retires (lodNear == 0, the fade test is skipped); on, both sides of the cross-fade use
        // the same distance.
        palmSS->addUniform(new osg::Uniform("lodNear",
                                            tw_tune::g_v.billboards ? tw_tune::g_v.vegLod : 0.0f));
    }

    // M1: alpha-cutout shadow twins (TW_ALPHASHADOW=0 skips them entirely -> old no-foliage-shadow
    // baseline). The shadow pass renders these with shadow_alpha instead of the depth-only program.
    const char* asEnv = std::getenv("TW_ALPHASHADOW");
    const bool wantShadow = !(asEnv && asEnv[0] == '0');
    osg::ref_ptr<osg::StateSet> palmShadowSS;
    if (wantShadow)
    {
        palmShadowSS = createShadowAlphaStateSet(1, NULL, g_tex.leafBroad.get(),
                                                 g_tex.frondAlbedo.get());
        if (palmShadowSS.valid()) g_palmShadow = new osg::Group;
    }
    if (g_palmShadow.valid()) g_palmShadow->setName("Tidewater_PalmShadowCasters");

    size_t verts = 0, tris = 0;
    for (std::map<long long, MeshBuilder*>::iterator it = palmTiles.map.begin();
         it != palmTiles.map.end(); ++it)
    {
        osg::Geometry* geom = it->second->finish();
        if (!geom) continue;
        verts += it->second->vertices->size();
        tris += it->second->indices->size() / 3;
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("Tidewater_Plants");
        geode->addDrawable(geom);
        if (palmSS.valid()) geode->setStateSet(palmSS.get());
        group->addChild(geode.get());
        if (g_palmShadow.valid() && palmShadowSS.valid())
        {
            osg::ref_ptr<osg::Geode> sh = new osg::Geode;
            sh->setName("Tidewater_PalmShadow");
            sh->addDrawable(geom);                     // shared arrays, shadow-era StateSet
            sh->setStateSet(palmShadowSS.get());
            g_palmShadow->addChild(sh.get());
        }
    }
    if (g_palmShadow.valid())
        OSG_NOTICE << "[Tidewater] Palm shadow casters: " << g_palmShadow->getNumChildren()
                   << " tiles (alpha-cutout twin of Vegetation)" << std::endl;

    // Young palms separated out of the shadow twins (receiver-only, same palm material).
    if (youngNoShadow && palmSS.valid())
    {
        for (std::map<long long, MeshBuilder*>::iterator it = youngTiles.map.begin();
             it != youngTiles.map.end(); ++it)
        {
            osg::Geometry* geom = it->second->finish();
            if (!geom) continue;
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName("Tidewater_YoungPalms");
            geode->addDrawable(geom);
            geode->setStateSet(palmSS.get());
            group->addChild(geode.get());
        }
    }

    // Far palm LOD: same material/state as the near mesh (the shader tells near from far by the
    // material id), no shadow twin (reference palm far has castShadow off).
    size_t farVerts = 0, farTris = 0;
    if (wantFar && palmSS.valid())
    {
        osg::ref_ptr<osg::Group> farGroup = new osg::Group;
        farGroup->setName("Tidewater_PalmFar");
        for (std::map<long long, MeshBuilder*>::iterator it = farTiles.map.begin();
             it != farTiles.map.end(); ++it)
        {
            osg::Geometry* geom = it->second->finish();
            if (!geom) continue;
            farVerts += it->second->vertices->size();
            farTris += it->second->indices->size() / 3;
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName("Tidewater_PalmFarTile");
            geode->addDrawable(geom);
            geode->setStateSet(palmSS.get());
            farGroup->addChild(geode.get());
        }
        group->addChild(farGroup.get());
        OSG_NOTICE << "[Tidewater] Palm far LOD: " << twVegData::recs[twVegData::PALM].size()
                   << " palms, " << farTiles.map.size() << " tiles, " << farVerts << " verts, "
                   << farTris << " tris (5-ring stem + 14 fronds segs 3 cross 1,"
                   << " near/far dither 112-128 m)" << std::endl;
    }
    OSG_NOTICE << "[Tidewater] Vegetation: " << palmTiles.map.size() << " plant tiles, "
               << verts << " verts, " << tris << " tris" << std::endl;
    return group.release();
}

} // namespace twVeg

#endif
