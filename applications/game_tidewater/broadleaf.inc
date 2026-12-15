// M1 Wave 5 / P1-1: reference broadleaf understory geometry.
//
// The reference builds five plants as real geometry (reference/src/world/vegetation/PlantGeometry.js):
//   * buildBanana     (seed 9 / 23)  - a clump of four pseudostems, each a leaf sheath tube plus
//                                      banana blades (addFrond with a full-width leaflet) and dead
//                                      hanging leaves; the blades are torn along the veins in the
//                                      fragment shader, the sheath painted in palm.frag;
//   * buildMonstera   (seed 41)      - long arching petioles ending in heart-shaped blades that
//                                      the fragment shader cuts into slits / fenestrations;
//   * buildElephantEar(seed 43)      - tall upright petioles, peltate heart blades;
//   * buildHeliconia  (seed 47)      - pseudostems with distichous paddle leaves and the upright
//                                      red bract inflorescence with yellow lips;
//   * buildStrelitzia (seed 53)      - a fan of stiff paddle leaves plus the bird-of-paradise
//                                      flower (green-purple spathe, orange sepals, blue tongue).
//
// Everything below is a port of those builders (same mulberry32 seed, same parameter order, same
// addTube / addBlade / addFrond math). The templates are built once per species and instanced at
// the scatter records (yaw + scale, mirrored x like the ferns so twWorldX = -x holds). Vertex
// attributes ride on the existing palm shader path, with material id = reference part:
//   uv    = (s, t, matId)   s < 0 marks a stem / petiole tube; matId 3 banana, 6 monstera,
//                           7 elephant ear, 8 heliconia leaf, 9 heliconia bract,
//                           10 strelitzia leaf, 11 bird-of-paradise flower part
//   colour = (age, W (blade half width, m), leaf seed, wind height fraction aVeg.y)
// The fragment shader (palm.frag) carries the reference vegBroadShape / vegBroadAlbedo /
// vegBroadStem and the banana mask/albedo, plus the reference fades (BROAD_FADE 85-105 m,
// BANANA_FADE 100-120 m).
//
// Also here: buildPalmFar (reference PlantGeometry.buildPalmFar): one low-poly palm - a 5-sided
// 5-ring stem and the near crown with the same 18-frond parameter list minus fronds 1/5/9/13,
// segs 3 / cross 1 / leafScale 1.15. Material ids 12 (stem) / 13 (frond) so palm.frag / palm.vert
// can cross-fade it against the near palm mesh with TW_PALMFAR (default on).
#ifndef TW_BROADLEAF_INC
#define TW_BROADLEAF_INC

namespace twBroad
{

// ---------------------------------------------------------------------------- deterministic RNG
// The reference's Noise.mulberry32 (MathUtils.js:51).
struct MRng
{
    unsigned int s;
    explicit MRng(unsigned int seed) : s(seed) {}
    float next()
    {
        s += 0x6D2B79F5u;
        unsigned int t = s;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return (float)((t ^ (t >> 14)) & 0xffffffffu) / 4294967296.0f;
    }
};

static inline float bsmooth(float a, float b, float x)
{
    float t = std::max(0.0f, std::min(1.0f, (x - a) / (b - a)));
    return t * t * (3.0f - 2.0f * t);
}

static inline osg::Vec3 vlerp(const osg::Vec3& a, const osg::Vec3& b, float t)
{
    return a + (b - a) * t;
}

// ---------------------------------------------------------------------------- template container
struct BVert
{
    osg::Vec3 p, n;
    osg::Vec4 c;        // age, W, leaf seed, wind height fraction
    osg::Vec3 uv;       // s, t, matId
};

struct Tpl
{
    std::vector<BVert> v;
    std::vector<unsigned int> idx;
    int tris() const { return (int)idx.size() / 3; }
    void quad(unsigned int a, unsigned int b, unsigned int c, unsigned int d)
    {
        idx.push_back(a); idx.push_back(b); idx.push_back(c);
        idx.push_back(a); idx.push_back(c); idx.push_back(d);
    }
    unsigned int vert(const osg::Vec3& p, const osg::Vec3& n, const osg::Vec4& c, const osg::Vec3& uv)
    {
        BVert x; x.p = p; x.n = n; x.c = c; x.uv = uv;
        v.push_back(x);
        return (unsigned int)v.size() - 1;
    }
};

// ---------------------------------------------------------------------------- outline envelopes
enum EnvKind
{
    ENV_HEART = 0, ENV_PADDLE, ENV_BRACT, ENV_SPATHE, ENV_SEPAL, ENV_TONGUE, ENV_FLAT
};

static float envAt(int kind, float y, float yBack)
{
    switch (kind)
    {
    case ENV_HEART:
        if (y < yBack) return 0.75f + 0.3f * (y / yBack);
        return std::pow(std::sin((float)M_PI * std::min(1.0f, 0.5f + 0.5f * (y - yBack) / (1.0f - yBack))),
                        0.75f) * 1.02f + 0.02f;
    case ENV_PADDLE:
        return std::pow(std::max(0.0f, std::sin((float)M_PI * std::min(1.0f, y * 1.02f))), 0.55f) * 1.02f + 0.02f;
    case ENV_BRACT:
        return std::sin((float)M_PI * std::min(1.0f, 0.15f + y * 0.9f)) * 1.02f + 0.05f;
    case ENV_SPATHE:
        return std::sin((float)M_PI * std::min(1.0f, 0.1f + y * 0.95f)) * 1.05f + 0.08f;
    case ENV_SEPAL:
        return std::sin((float)M_PI * std::min(1.0f, 0.2f + y * 0.8f)) + 0.1f;
    case ENV_TONGUE:
    default:
        return 0.9f;
    }
}

// ---------------------------------------------------------------------------- tube (stems, petioles)
// reference PlantGeometry.addTube: uv.x = -1 + 0.5 f (negative => tube), uv.y = around; colour
// carries (age, 0.1, leaf seed, wind height fraction). radiusMode 0 = banana sheath (with the
// flared foot), 1 = linear r0 -> r1.
static void addTube(Tpl& t, const std::vector<osg::Vec3>& pts, float r0, float r1, int radial,
                    float part, float age, float fseed, float s0, float s1, int radiusMode)
{
    const osg::Vec3 up(0.0f, 1.0f, 0.0f);
    const unsigned int start = (unsigned int)t.v.size();
    const int n = (int)pts.size();
    for (int i = 0; i < n; ++i)
    {
        osg::Vec3 T = pts[(size_t)std::min(n - 1, i + 1)] - pts[(size_t)std::max(0, i - 1)];
        T.normalize();
        osg::Vec3 X = T ^ up;
        if (X.length2() < 1e-4f) X = osg::Vec3(1.0f, 0.0f, 0.0f);
        X.normalize();
        osg::Vec3 Y = X ^ T; Y.normalize();
        const float f = (n > 1) ? (float)i / (float)(n - 1) : 0.0f;
        const float r = (radiusMode == 0)
            ? r0 * (1.0f - 0.35f * f) * (1.0f + 0.25f * std::exp(-f * 7.0f))
            : (r0 + (r1 - r0) * f);
        const float h = s0 + (s1 - s0) * f;
        for (int j = 0; j <= radial; ++j)
        {
            const float a = (float)j / (float)radial * 2.0f * (float)M_PI;
            osg::Vec3 nrm = X * std::cos(a) + Y * std::sin(a);
            osg::Vec3 p = pts[(size_t)i] + nrm * r;
            t.vert(p, nrm, osg::Vec4(age, 0.1f, fseed, h),
                   osg::Vec3(-1.0f + 0.5f * f, (float)j / (float)radial, part));
        }
    }
    for (int i = 0; i < n - 1; ++i)
        for (int j = 0; j < radial; ++j)
        {
            const unsigned int a = start + (unsigned int)(i * (radial + 1) + j);
            const unsigned int c = a + (unsigned int)(radial + 1);
            t.quad(a, a + 1, c + 1, c);
        }
}

// Petiole centre line: arches from origin (elevation el0) to el1 (reference petiolePoints).
static std::vector<osg::Vec3> petiolePoints(const osg::Vec3& origin, const osg::Vec3& dirH,
                                            float length, float el0, float el1, int segs)
{
    std::vector<osg::Vec3> pts;
    pts.push_back(origin);
    osg::Vec3 p = origin;
    const osg::Vec3 up(0.0f, 1.0f, 0.0f);
    for (int k = 0; k < segs; ++k)
    {
        const float f = (k + 0.5f) / (float)segs;
        const float el = el0 + (el1 - el0) * f * f;
        osg::Vec3 d = dirH * std::cos(el) + up * std::sin(el);
        p += d * (length / (float)segs);
        pts.push_back(p);
    }
    return pts;
}

// ---------------------------------------------------------------------------- blade (broad leaves)
// reference PlantGeometry.addBlade: grid along the midrib (uv.x = y, uv.y = x * env) with the
// reference grid normals, cup / roll / wave and the reference winding (reversed here because the
// instance mirrors local x and the upper side has to stay the front face).
struct BladeOpt
{
    osg::Vec3 attach, dirH;
    float pitch, bend, L, W, yBack, cup, roll, wave;
    int env, segsY, segsX;
    float part, age, fseed, s0;
};

static void addBlade(Tpl& t, const BladeOpt& o)
{
    const osg::Vec3 up(0.0f, 1.0f, 0.0f);
    const osg::Vec3 S = osg::Vec3(-o.dirH.z(), 0.0f, o.dirH.x());
    struct Mid { osg::Vec3 p, T, S, N; float y; };
    std::vector<Mid> mid((size_t)o.segsY + 1);
    {
        osg::Vec3 T0 = o.dirH * std::cos(o.pitch) + up * std::sin(o.pitch);
        osg::Vec3 p = o.attach + T0 * (-o.yBack * o.L);
        for (int k = 0; k <= o.segsY; ++k)
        {
            const float y = (float)k / (float)o.segsY;
            const float f = std::max(0.0f, (y - o.yBack) / (1.0f - o.yBack));
            const float el = o.pitch - o.bend * std::pow(f, 1.4f);
            osg::Vec3 T = o.dirH * std::cos(el) + up * std::sin(el);
            T.normalize();
            // rotate S about T by roll * (0.4 + 0.6 f) (Rodrigues)
            const float ang = o.roll * (0.4f + 0.6f * f);
            const float ca = std::cos(ang), sa = std::sin(ang);
            osg::Vec3 Sr = S * ca + (T ^ S) * sa + T * (T * S) * (1.0f - ca);
            Sr.normalize();
            osg::Vec3 N = Sr ^ T; N.normalize();
            mid[(size_t)k].p = p; mid[(size_t)k].T = T; mid[(size_t)k].S = Sr;
            mid[(size_t)k].N = N; mid[(size_t)k].y = y;
            if (k < o.segsY) p += T * (o.L / (float)o.segsY);
        }
    }
    const int nx = 2 * o.segsX;
    std::vector<std::vector<osg::Vec3> > grid((size_t)o.segsY + 1);
    std::vector<std::vector<osg::Vec3> > gn((size_t)o.segsY + 1);
    for (int k = 0; k <= o.segsY; ++k)
    {
        const Mid& m = mid[(size_t)k];
        const float e = std::max(envAt(o.env, m.y, o.yBack), 0.02f);
        grid[(size_t)k].resize((size_t)nx + 1);
        gn[(size_t)k].resize((size_t)nx + 1);
        for (int j = -o.segsX; j <= o.segsX; ++j)
        {
            const float x = (float)j / (float)o.segsX;
            const float xa = std::fabs(x);
            const float wv = o.wave * std::sin(m.y * 23.0f + o.fseed * 40.0f + (x > 0.0f ? 1.7f : 0.0f)) * xa;
            const osg::Vec3 q = m.p + m.S * (x * e * o.W) + m.N * ((o.cup * xa * xa + wv) * e * o.W);
            grid[(size_t)k][(size_t)(j + o.segsX)] = q;
        }
    }
    for (int k = 0; k <= o.segsY; ++k)
    {
        const int ka = std::max(0, k - 1), kb = std::min(o.segsY, k + 1);
        for (int j = 0; j <= nx; ++j)
        {
            const int ja = std::max(0, j - 1), jb = std::min(nx, j + 1);
            osg::Vec3 v1 = grid[(size_t)kb][(size_t)j] - grid[(size_t)ka][(size_t)j];
            osg::Vec3 v2 = grid[(size_t)k][(size_t)jb] - grid[(size_t)k][(size_t)ja];
            osg::Vec3 n = v2 ^ v1;
            if (n.length2() < 1e-12f) n = mid[(size_t)k].N;
            n.normalize();
            if (n * mid[(size_t)k].N < 0.0f) n = -n;
            gn[(size_t)k][(size_t)j] = n;
        }
    }
    std::vector<std::vector<unsigned int> > ids((size_t)o.segsY + 1);
    for (int k = 0; k <= o.segsY; ++k)
    {
        const float y = (float)k / (float)o.segsY;
        const float h = o.s0 + (1.0f - o.s0) * y;
        ids[(size_t)k].resize((size_t)nx + 1);
        for (int j = 0; j <= nx; ++j)
        {
            const float x = (float)(j - o.segsX) / (float)o.segsX;
            const float e = std::max(envAt(o.env, y, o.yBack), 0.02f);
            ids[(size_t)k][(size_t)j] = t.vert(grid[(size_t)k][(size_t)j], gn[(size_t)k][(size_t)j],
                osg::Vec4(o.age, o.W, o.fseed, h), osg::Vec3(y, x * e, o.part));
        }
    }
    for (int k = 0; k < o.segsY; ++k)
        for (int j = 0; j < nx; ++j)
        {
            const unsigned int a = ids[(size_t)k][(size_t)j];
            const unsigned int b = ids[(size_t)k][(size_t)(j + 1)];
            const unsigned int c = ids[(size_t)k + 1][(size_t)(j + 1)];
            const unsigned int d = ids[(size_t)k + 1][(size_t)j];
            // reference quad(a,b,c,d), reversed for the mirrored instance transform
            t.quad(a, c, b, d);
        }
}

// ---------------------------------------------------------------------------- banana blade
// reference buildBanana's addFrond call: a full-width two-wing blade, torn along its veins in
// palm.frag. Same construction as PlantGeometry.addFrond, with the reference banana parameters:
//   leafLen = W * sqrt(sin(pi * clamp((s - 0.1) / 0.9))) * (dead ? 0.6 : 1), leafAngle 1.45,
//   droop = dead ? 0.9 : 0.2 + 0.45 s + 0.2 a, curl = dead ? 0.5 : 0.15, bendPow 1.6.
static void addBananaFrond(Tpl& t, const osg::Vec3& origin, float azimuth, float elevation,
                           float bend, float bendPow, float twist, float roll, float length,
                           int segs, float W, float droopBase, float droopSlope, float curl,
                           float age, float fseed, float sBase, bool dead)
{
    const osg::Vec3 up(0.0f, 1.0f, 0.0f);
    std::vector<osg::Vec3> pts;
    pts.reserve((size_t)segs + 1);
    osg::Vec3 p = origin;
    for (int k = 0; k <= segs; ++k)
    {
        pts.push_back(p);
        const float sm = (k + 0.5f) / (float)segs;
        const float el = elevation - bend * std::pow(sm, bendPow);
        const float az = azimuth + twist * sm;
        osg::Vec3 dir(std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az));
        p += dir * (length / (float)segs);
    }
    const osg::Vec3 azPerp(-std::sin(azimuth), 0.0f, std::cos(azimuth));
    for (int wing = 0; wing < 2; ++wing)
    {
        const float sigma = (wing == 0) ? -1.0f : 1.0f;
        std::vector<std::vector<osg::Vec3> > grid((size_t)segs + 1);
        std::vector<std::vector<osg::Vec3> > gn((size_t)segs + 1);
        std::vector<osg::Vec3> nupAt((size_t)segs + 1);
        for (int k = 0; k <= segs; ++k)
        {
            const float s = (float)k / (float)segs;
            osg::Vec3 T = pts[(size_t)std::min(segs, k + 1)] - pts[(size_t)std::max(0, k - 1)];
            T.normalize();
            osg::Vec3 S = T ^ up;
            if (S.length2() < 0.04f) S = azPerp;
            S.normalize();
            osg::Vec3 Nup = S ^ T; Nup.normalize();
            const float arg = std::max(0.0f, std::min(1.0f, (s - 0.1f) / 0.9f));
            float Ll = W * std::sqrt(std::max(0.0f, std::sin((float)M_PI * arg))) * (dead ? 0.6f : 1.0f);
            Ll = std::max(Ll, 0.03f);
            const float al = 1.45f;
            const float be = droopBase + droopSlope * s + sigma * roll * s * s;
            osg::Vec3 side = S * (sigma * std::cos(be)) - Nup * std::sin(be);
            osg::Vec3 ld = T * std::cos(al) + side * std::sin(al);
            ld.normalize();
            nupAt[(size_t)k] = Nup;
            grid[(size_t)k].resize(2);
            gn[(size_t)k].resize(2);
            for (int j = 0; j <= 1; ++j)
            {
                const float tt = (float)j;
                grid[(size_t)k][(size_t)j] = pts[(size_t)k] + ld * (Ll * tt)
                                           - Nup * (Ll * curl * tt * tt);
            }
        }
        for (int k = 0; k <= segs; ++k)
        {
            const int ka = std::max(0, k - 1), kb = std::min(segs, k + 1);
            for (int j = 0; j <= 1; ++j)
            {
                const int ja = std::max(0, j - 1), jb = std::min(1, j + 1);
                osg::Vec3 v1 = grid[(size_t)kb][(size_t)j] - grid[(size_t)ka][(size_t)j];
                osg::Vec3 v2 = grid[(size_t)k][(size_t)jb] - grid[(size_t)k][(size_t)ja];
                osg::Vec3 n = v1 ^ v2;
                if (n.length2() < 1e-12f) n = nupAt[(size_t)k];
                n.normalize();
                if (n * nupAt[(size_t)k] < 0.0f) n = -n;
                gn[(size_t)k][(size_t)j] = n;
            }
        }
        std::vector<std::vector<unsigned int> > ids((size_t)segs + 1);
        for (int k = 0; k <= segs; ++k)
        {
            const float s = (float)k / (float)segs;
            ids[(size_t)k].resize(2);
            for (int j = 0; j <= 1; ++j)
            {
                const float h = sBase + (1.0f - sBase) * s;
                ids[(size_t)k][(size_t)j] = t.vert(grid[(size_t)k][(size_t)j], gn[(size_t)k][(size_t)j],
                    osg::Vec4(age, W, fseed, h), osg::Vec3(s, (float)j, 3.0f));
            }
        }
        for (int k = 0; k < segs; ++k)
        {
            const unsigned int a = ids[(size_t)k][0];
            const unsigned int b = ids[(size_t)k + 1][0];
            const unsigned int c = ids[(size_t)k + 1][1];
            const unsigned int d = ids[(size_t)k][1];
            // reference: sigma>0 quad(a,d,c,b); sigma<0 quad(a,b,c,d); reversed for mirror
            if (sigma > 0.0f) { t.idx.push_back(a); t.idx.push_back(c); t.idx.push_back(d);
                                t.idx.push_back(a); t.idx.push_back(b); t.idx.push_back(c); }
            else              { t.idx.push_back(a); t.idx.push_back(c); t.idx.push_back(b);
                                t.idx.push_back(a); t.idx.push_back(d); t.idx.push_back(c); }
        }
    }
}

// ---------------------------------------------------------------------------- species templates
static Tpl g_bananaA, g_bananaB, g_monstera, g_elephant, g_heliconia, g_strelitzia;
static bool g_built = false;

// reference PlantGeometry.buildBanana(seed, b)
static void buildBananaTpl(Tpl& t, unsigned int seed)
{
    MRng rand(seed);
    struct Stem { float h, r; int leaves, dead; float off; bool sucker; };
    Stem stems[4];
    stems[0].h = 2.1f + rand.next() * 0.5f; stems[0].r = 0.12f;  stems[0].leaves = 8; stems[0].dead = 3; stems[0].off = 0.0f;  stems[0].sucker = false;
    stems[1].h = 1.3f + rand.next() * 0.4f; stems[1].r = 0.085f; stems[1].leaves = 6; stems[1].dead = 1; stems[1].off = 0.32f; stems[1].sucker = false;
    stems[2].h = 0.55f + rand.next() * 0.25f; stems[2].r = 0.05f; stems[2].leaves = 3; stems[2].dead = 0; stems[2].off = 0.3f; stems[2].sucker = true;
    stems[3].h = 0.35f + rand.next() * 0.2f; stems[3].r = 0.04f; stems[3].leaves = 3; stems[3].dead = 0; stems[3].off = 0.28f; stems[3].sucker = true;
    const float kTwoPi = 6.2831853f;
    float az0 = rand.next() * (float)M_PI * 2.0f;
    for (int si = 0; si < 4; ++si)
    {
        const Stem& st = stems[si];
        az0 += 2.1f + rand.next() * 0.8f;
        const osg::Vec3 base(std::cos(az0) * st.off, 0.0f, std::sin(az0) * st.off);
        const float leanA = (st.off > 0.0f) ? az0 : rand.next() * (float)M_PI * 2.0f;
        const float leanK = (st.off > 0.0f ? 0.1f : 0.04f) + rand.next() * 0.05f;
        const osg::Vec3 lean(std::cos(leanA) * leanK, 0.0f, std::sin(leanA) * leanK);
        std::vector<osg::Vec3> pts;
        for (int k = 0; k <= 3; ++k)
        {
            const float f = (float)k / 3.0f;
            pts.push_back(base + osg::Vec3(0.0f, st.h * f, 0.0f) + lean * (st.h * f * f));
        }
        const osg::Vec3 top = pts[3];
        const float sTop = std::min(0.55f, 0.2f + st.h * 0.15f);
        const float sd = rand.next();
        const float ph = rand.next();
        addTube(t, pts, st.r, 0.0f, st.sucker ? 4 : 6, 3.0f, 0.0f, sd, 0.0f, sTop, 0);
        const int n = st.leaves + st.dead;
        for (int i = 0; i < n; ++i)
        {
            const bool dead = (i >= st.leaves);
            const float a = (float)i / (float)std::max(1, st.leaves - 1);
            const float az = (float)i * 2.39996f + rand.next() * 0.6f;
            const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
            const float scale = st.sucker ? (0.35f + rand.next() * 0.15f) : (st.h / 2.4f);
            const float Lf = (1.9f + 0.8f * rand.next()) * scale * (dead ? 0.85f : 1.0f);
            const float W = (st.sucker ? 0.14f : (0.3f + 0.08f * rand.next()))
                          * (st.sucker ? 1.0f : std::max(0.6f, scale));
            const float dy = (dead ? (0.15f + rand.next() * 0.35f) : (a * 0.2f)) * st.h;
            const osg::Vec3 origin = top + osg::Vec3(dirH.x() * st.r * 0.5f, -dy, dirH.z() * st.r * 0.5f);
            const float elev = dead ? (-0.9f - rand.next() * 0.5f)
                                    : ((st.sucker ? 1.25f : (1.2f - 0.85f * a)) + (rand.next() - 0.5f) * 0.25f);
            const float bend = dead ? 0.35f
                                    : (st.sucker ? 0.5f : (1.0f + 1.3f * a + rand.next() * 0.4f));
            const float twist = (rand.next() - 0.5f) * 0.5f;
            const int segs = dead ? 3 : (st.sucker ? 3 : 5);
            const float roll = (rand.next() - 0.5f) * 0.8f;
            const float age = dead ? (0.92f + rand.next() * 0.06f) : (a * 0.45f + rand.next() * 0.15f);
            const float fs = rand.next();
            const float phase = rand.next();
            (void)phase;
            const float droopBase = dead ? 0.9f : (0.2f + 0.2f * a);
            const float droopSlope = dead ? 0.0f : 0.45f;
            const float curl = dead ? 0.5f : 0.15f;
            addBananaFrond(t, origin, az, elev, bend, 1.6f, twist, roll, Lf, segs, W,
                           droopBase, droopSlope, curl, age, fs, sTop, dead);
        }
    }
    (void)kTwoPi;
}

// reference PlantGeometry.buildMonstera(seed = 41)
static void buildMonsteraTpl(Tpl& t)
{
    MRng rand(41);
    const int n = 8;
    for (int i = 0; i < n; ++i)
    {
        const float az = (float)i * 2.39996f + rand.next() * 0.5f;
        const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
        const float age = (i == 1 || i == 5) ? 0.1f : (i == 6 ? 0.95f : (0.4f + rand.next() * 0.4f));
        const bool mature = age > 0.3f;
        const float Lp = (mature ? (0.65f + rand.next() * 0.45f) : (0.35f + rand.next() * 0.2f))
                       * (age > 0.9f ? 0.8f : 1.0f);
        const osg::Vec3 origin(dirH.x() * 0.06f, 0.02f, dirH.z() * 0.06f);
        std::vector<osg::Vec3> pts = petiolePoints(origin, dirH, Lp, 1.35f - rand.next() * 0.2f,
                                                   (age > 0.9f ? 0.0f : 0.55f) + rand.next() * 0.25f, 4);
        const float L = mature ? (0.55f + rand.next() * 0.35f) : (0.28f + rand.next() * 0.1f);
        const float W = L * 0.47f;
        const float ph = rand.next();
        const float sd = rand.next();
        addTube(t, pts, 0.016f, 0.011f, 3, 6.0f, age, sd, 0.0f, 0.45f, 1);
        BladeOpt bo;
        bo.attach = pts.back(); bo.dirH = dirH;
        bo.pitch = (age > 0.9f ? -0.9f : (-0.15f - rand.next() * 0.35f));
        bo.bend = 0.35f + rand.next() * 0.35f;
        bo.L = L; bo.W = W; bo.yBack = 0.16f;
        bo.env = ENV_HEART; bo.cup = 0.12f; bo.roll = (rand.next() - 0.5f) * 0.5f; bo.wave = 0.03f;
        bo.segsY = 6; bo.segsX = 2;
        bo.part = 6.0f; bo.age = age; bo.fseed = rand.next(); bo.s0 = 0.45f;
        (void)ph;
        addBlade(t, bo);
    }
}

// reference PlantGeometry.buildElephantEar(seed = 43)
static void buildElephantTpl(Tpl& t)
{
    MRng rand(43);
    const int n = 8;
    for (int i = 0; i < n; ++i)
    {
        const float az = (float)i * 2.39996f + rand.next() * 0.4f;
        const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
        const float age = (i == 6) ? 0.95f : (i == 7 ? 0.1f : (0.2f + rand.next() * 0.5f));
        const float Lp = (0.8f + rand.next() * 0.6f) * (age > 0.9f ? 0.75f : 1.0f);
        const osg::Vec3 origin(dirH.x() * 0.05f, 0.02f, dirH.z() * 0.05f);
        std::vector<osg::Vec3> pts = petiolePoints(origin, dirH, Lp, 1.45f,
                                                   (age > 0.9f ? 0.5f : 1.05f) + rand.next() * 0.25f, 4);
        const float L = (0.75f + rand.next() * 0.5f) * (age < 0.15f ? 0.6f : 1.0f);
        const float W = L * 0.42f;
        const float ph = rand.next();
        const float sd = rand.next();
        addTube(t, pts, 0.03f, 0.016f, 4, 7.0f, age, sd, 0.0f, 0.5f, 1);
        BladeOpt bo;
        bo.attach = pts.back(); bo.dirH = dirH;
        bo.pitch = -0.45f - rand.next() * 0.45f - (age > 0.9f ? 0.5f : 0.0f);
        bo.bend = 0.3f + rand.next() * 0.25f;
        bo.L = L; bo.W = W; bo.yBack = 0.3f;
        bo.env = ENV_HEART; bo.cup = -0.1f; bo.roll = (rand.next() - 0.5f) * 0.4f; bo.wave = 0.05f;
        bo.segsY = 7; bo.segsX = 2;
        bo.part = 7.0f; bo.age = age; bo.fseed = rand.next(); bo.s0 = 0.5f;
        (void)ph;
        addBlade(t, bo);
    }
}

// reference PlantGeometry.buildHeliconia(seed = 47)
static void buildHeliconiaTpl(Tpl& t)
{
    MRng rand(47);
    const int stems = 5;
    for (int i = 0; i < stems; ++i)
    {
        const float a = (float)i * 2.39996f + rand.next() * 0.6f;
        const float r0 = 0.05f + rand.next() * 0.22f;
        const osg::Vec3 base(std::cos(a) * r0, 0.0f, std::sin(a) * r0);
        const float h = 1.1f + rand.next() * 1.0f;
        const float lk = 0.08f + rand.next() * 0.1f;
        const osg::Vec3 lean(std::cos(a) * lk, 0.0f, std::sin(a) * lk);
        const osg::Vec3 top = base + osg::Vec3(0.0f, h, 0.0f) + lean * h;
        const float ph = rand.next();
        const float sd = rand.next();
        std::vector<osg::Vec3> pts;
        for (int k = 0; k <= 4; ++k) pts.push_back(vlerp(base, top, (float)k / 4.0f));
        addTube(t, pts, 0.028f, 0.016f, 4, 8.0f, 0.3f, sd, 0.0f, 0.55f, 1);
        const float plane = rand.next() * (float)M_PI;
        const int nl = 3 + (int)std::floor(rand.next() * 2.0f);
        for (int k = 0; k < nl; ++k)
        {
            const float side = (k % 2) ? 1.0f : -1.0f;
            const float az = plane + (side > 0.0f ? 0.0f : (float)M_PI) + (rand.next() - 0.5f) * 0.3f;
            const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
            const osg::Vec3 at = vlerp(base, top, 0.45f + 0.5f * ((float)k / (float)nl));
            float age;
            if (k == 0 && rand.next() < 0.5f) age = 0.95f;
            else age = 0.2f + rand.next() * 0.4f;
            const float Lp = 0.15f + rand.next() * 0.15f;
            std::vector<osg::Vec3> lp = petiolePoints(at, dirH, Lp, 1.2f, 1.0f, 3);
            addTube(t, lp, 0.01f, 0.01f, 3, 8.0f, age, sd, 0.5f, 0.6f, 1);
            const float L = 0.8f + rand.next() * 0.5f;
            BladeOpt bo;
            bo.attach = lp.back(); bo.dirH = dirH;
            bo.pitch = (age > 0.9f ? -0.4f : (0.85f + rand.next() * 0.3f));
            bo.bend = (age > 0.9f ? 1.4f : (0.9f + rand.next() * 0.5f));
            bo.L = L; bo.W = L * 0.15f; bo.yBack = 0.0f;
            bo.env = ENV_PADDLE; bo.cup = 0.25f; bo.roll = (rand.next() - 0.5f) * 0.6f; bo.wave = 0.02f;
            bo.segsY = 6; bo.segsX = 1;
            bo.part = 8.0f; bo.age = age; bo.fseed = rand.next(); bo.s0 = 0.6f;
            (void)ph;
            addBlade(t, bo);
        }
        if (rand.next() < 0.6f)
        {
            const int nb = 6 + (int)std::floor(rand.next() * 3.0f);
            const osg::Vec3 H0 = top;
            const float Lax = 0.45f + rand.next() * 0.15f;
            const float baz = plane + (float)M_PI * 0.5f;
            for (int k = 0; k < nb; ++k)
            {
                const float f = (float)k / (float)(nb - 1);
                const osg::Vec3 at = H0 + osg::Vec3(0.0f, Lax * f * 0.9f + 0.04f, 0.0f);
                const float az = baz + ((k % 2) ? 0.0f : (float)M_PI);
                const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
                const float L = 0.22f * (1.0f - 0.45f * f);
                BladeOpt bo;
                bo.attach = at; bo.dirH = dirH;
                bo.pitch = 0.5f; bo.bend = -0.35f;
                bo.L = L; bo.W = L * 0.3f; bo.yBack = 0.0f;
                bo.env = ENV_BRACT; bo.cup = 1.2f; bo.roll = 0.0f; bo.wave = 0.0f;
                bo.segsY = 3; bo.segsX = 1;
                bo.part = 9.0f; bo.age = f; bo.fseed = rand.next(); bo.s0 = 0.62f;
                addBlade(t, bo);
            }
            std::vector<osg::Vec3> ax;
            ax.push_back(H0);
            ax.push_back(H0 + osg::Vec3(0.0f, Lax, 0.0f));
            addTube(t, ax, 0.009f, 0.009f, 3, 9.0f, 0.0f, sd, 0.6f, 0.65f, 1);
        }
    }
}

// reference PlantGeometry.buildStrelitzia(seed = 53)
static void buildStrelitziaTpl(Tpl& t)
{
    MRng rand(53);
    const int n = 11;
    for (int i = 0; i < n; ++i)
    {
        const float side = (i % 2) ? 1.0f : -1.0f;
        const float az = 0.3f + (side > 0.0f ? 0.0f : (float)M_PI) + (rand.next() - 0.5f) * 0.9f;
        const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
        const float age = (i == 9) ? 0.95f : (0.2f + rand.next() * 0.5f);
        const float Lp = 0.55f + rand.next() * 0.45f;
        const osg::Vec3 origin((rand.next() - 0.5f) * 0.12f, 0.02f, (rand.next() - 0.5f) * 0.12f);
        std::vector<osg::Vec3> pts = petiolePoints(origin, dirH, Lp, 1.45f,
                                                   (age > 0.9f ? 0.6f : 1.15f) + rand.next() * 0.2f, 4);
        const float L = 0.45f + rand.next() * 0.2f;
        const float ph = rand.next();
        const float sd = rand.next();
        addTube(t, pts, 0.012f, 0.008f, 3, 10.0f, age, sd, 0.0f, 0.5f, 1);
        BladeOpt bo;
        bo.attach = pts.back(); bo.dirH = dirH;
        bo.pitch = (age > 0.9f ? 0.2f : (1.0f + rand.next() * 0.3f));
        bo.bend = 0.25f + rand.next() * 0.2f;
        bo.L = L; bo.W = L * 0.2f; bo.yBack = 0.0f;
        bo.env = ENV_PADDLE; bo.cup = 0.2f; bo.roll = (rand.next() - 0.5f) * 0.5f; bo.wave = 0.02f;
        bo.segsY = 5; bo.segsX = 1;
        bo.part = 10.0f; bo.age = age; bo.fseed = rand.next(); bo.s0 = 0.5f;
        addBlade(t, bo);
    }
    const int flowers = 2 + (int)std::floor(rand.next() * 2.0f);
    for (int i = 0; i < flowers; ++i)
    {
        const float az = rand.next() * (float)M_PI * 2.0f;
        const osg::Vec3 dirH(std::cos(az), 0.0f, std::sin(az));
        const osg::Vec3 base((rand.next() - 0.5f) * 0.15f, 0.02f, (rand.next() - 0.5f) * 0.15f);
        const osg::Vec3 top = base + osg::Vec3(dirH.x() * 0.08f, 0.85f + rand.next() * 0.3f, dirH.z() * 0.08f);
        const float ph = rand.next();
        const float sd = rand.next();
        std::vector<osg::Vec3> st;
        st.push_back(base);
        st.push_back(vlerp(base, top, 0.5f));
        st.push_back(top);
        addTube(t, st, 0.01f, 0.01f, 3, 10.0f, 0.3f, sd, 0.0f, 0.55f, 1);
        {
            BladeOpt bo;
            bo.attach = top; bo.dirH = dirH;
            bo.pitch = 0.12f; bo.bend = 0.15f;
            bo.L = 0.19f; bo.W = 0.022f; bo.yBack = 0.1f;
            bo.env = ENV_SPATHE; bo.cup = 1.5f; bo.roll = 0.0f; bo.wave = 0.0f;
            bo.segsY = 4; bo.segsX = 1;
            bo.part = 11.0f; bo.age = 0.0f; bo.fseed = rand.next(); bo.s0 = 0.55f;
            addBlade(t, bo);
        }
        const osg::Vec3 at = top + dirH * 0.05f + osg::Vec3(0.0f, 0.02f, 0.0f);
        for (int k = 0; k < 3; ++k)
        {
            const float a2 = az + ((float)k - 1.0f) * 0.35f;
            const osg::Vec3 d2(std::cos(a2), 0.0f, std::sin(a2));
            BladeOpt bo;
            bo.attach = at; bo.dirH = d2;
            bo.pitch = 1.0f + (rand.next() - 0.5f) * 0.3f; bo.bend = -0.3f;
            bo.L = 0.11f + rand.next() * 0.03f; bo.W = 0.012f; bo.yBack = 0.0f;
            bo.env = ENV_SEPAL; bo.cup = 0.3f; bo.roll = 0.0f; bo.wave = 0.0f;
            bo.segsY = 2; bo.segsX = 1;
            bo.part = 11.0f; bo.age = 0.5f; bo.fseed = rand.next(); bo.s0 = 0.6f;
            addBlade(t, bo);
        }
        {
            BladeOpt bo;
            bo.attach = at; bo.dirH = dirH;
            bo.pitch = 0.55f; bo.bend = 0.1f;
            bo.L = 0.09f; bo.W = 0.008f; bo.yBack = 0.0f;
            bo.env = ENV_TONGUE; bo.cup = 0.4f; bo.roll = 0.0f; bo.wave = 0.0f;
            bo.segsY = 2; bo.segsX = 1;
            bo.part = 11.0f; bo.age = 1.0f; bo.fseed = rand.next(); bo.s0 = 0.6f;
            addBlade(t, bo);
        }
    }
}

static void ensureTemplates()
{
    if (g_built) return;
    g_built = true;
    buildBananaTpl(g_bananaA, 9);
    buildBananaTpl(g_bananaB, 23);
    buildMonsteraTpl(g_monstera);
    buildElephantTpl(g_elephant);
    buildHeliconiaTpl(g_heliconia);
    buildStrelitziaTpl(g_strelitzia);
}

// ---------------------------------------------------------------------------- instancing
// Same local -> world transform as the ferns: local x east, y up, z south; world = record yaw +
// scale with local x mirrored (twWorldX = -x). The instance transform is an involution, so the
// normals use the same matrix.
static void emitTpl(MeshBuilder& mesh, const Tpl& tpl, const twVegData::Rec& r)
{
    const float s = std::max(0.35f, r.s);
    const float cy = std::cos(r.yaw), sn = std::sin(r.yaw);
    const unsigned int vbase = (unsigned int)mesh.vertices->size();
    for (size_t i = 0; i < tpl.v.size(); ++i)
    {
        const BVert& v = tpl.v[i];
        const float lx = -v.p.x() * s, ly = v.p.y() * s, lz = v.p.z() * s;
        const osg::Vec3 P(r.x + lx * cy + lz * sn, r.y - lx * sn + lz * cy, r.z + ly);
        const float nx = -v.n.x(), ny = v.n.y(), nz = v.n.z();
        osg::Vec3 N(nx * cy + nz * sn, -nx * sn + nz * cy, ny);
        if (N.length2() > 1e-12f) N.normalize(); else N = osg::Vec3(0.0f, 0.0f, 1.0f);
        mesh.addVertex(P, N, v.c, v.uv);
    }
    for (size_t i = 0; i < tpl.idx.size(); ++i)
        mesh.indices->push_back(vbase + tpl.idx[i]);
}

struct Stats
{
    int built[5];       // banana, monstera, elephant, heliconia, strelitzia
    int total[5];
    size_t verts, tris;
};

// Reference near-query radius: BANANA_FADE[1]+10 = 130 m, BROAD_FADE[1]+10 = 115 m from the
// camera. The port is a static build, so "from the camera" is approximated by the union of the
// review cameras (beach/palms = 0,-60; village = 62,-62; forest = -40,-185); the fragment shader
// still dithers every plant against the real eye distance, so extra plants built near a camera
// stay invisible from the other views (aerial is >150 m from all of them, matching the reference
// where BROAD/BANANA are out of range in the aerial view).
static const float g_anchor[3][2] = { { 0.0f, -60.0f }, { 62.0f, -62.0f }, { -40.0f, -185.0f } };
static bool nearAnchor(float x, float y, float radius)
{
    for (int i = 0; i < 3; ++i)
    {
        const float dx = x - g_anchor[i][0], dy = y - g_anchor[i][1];
        if (dx * dx + dy * dy <= radius * radius) return true;
    }
    return false;
}

static void buildSpecies(Tiles& tiles, int type, const Tpl& tpl, float radius, int slot, Stats& st)
{
    for (size_t i = 0; i < twVegData::recs[type].size(); ++i)
    {
        const twVegData::Rec& r = twVegData::recs[type][i];
        ++st.total[slot];
        if (!nearAnchor(r.x, r.y, radius)) continue;
        MeshBuilder& mesh = *tiles.at(r.x, r.y);
        emitTpl(mesh, tpl, r);
        ++st.built[slot];
        st.verts += tpl.v.size();
        st.tris += (size_t)tpl.tris();
    }
}

// Banana has two reference variants (seeds 9 and 23), picked by rec.seed < 0.5 (Vegetation.js:167).
static void buildBananas(Tiles& tiles, Stats& st)
{
    for (size_t i = 0; i < twVegData::recs[twVegData::BANANA].size(); ++i)
    {
        const twVegData::Rec& r = twVegData::recs[twVegData::BANANA][i];
        ++st.total[0];
        if (!nearAnchor(r.x, r.y, 130.0f)) continue;
        MeshBuilder& mesh = *tiles.at(r.x, r.y);
        emitTpl(mesh, (r.seed < 0.5f) ? g_bananaA : g_bananaB, r);
        ++st.built[0];
        const Tpl& bt = (r.seed < 0.5f) ? g_bananaA : g_bananaB;
        st.verts += bt.v.size();
        st.tris += (size_t)bt.tris();
    }
}

static Stats buildAll(Tiles& tiles)
{
    ensureTemplates();
    Stats st;
    std::memset(&st, 0, sizeof(st));
    buildBananas(tiles, st);
    buildSpecies(tiles, twVegData::MONSTERA, g_monstera, 115.0f, 1, st);
    buildSpecies(tiles, twVegData::ELEPHANT, g_elephant, 115.0f, 2, st);
    buildSpecies(tiles, twVegData::HELICONIA, g_heliconia, 115.0f, 3, st);
    buildSpecies(tiles, twVegData::STRELITZIA, g_strelitzia, 115.0f, 4, st);
    return st;
}

// ---------------------------------------------------------------------------- palm far LOD
// reference PlantGeometry.buildPalmFar: addStem(radial 5, rows [-.03,.03,.2,.6,1], palmRadius,
// Hgeo 10, no cap) + the near frond parameter list with fronds 1/5/9/13 dropped, each segs 3,
// cross 1, leafScale 1.15. The port keeps the near palm's actual height and buried-trunk
// convention; the frond parameter list is generated with the same mt19937 sequence as
// addPalmTree so the far crown is the same crown with fewer segments (no silhouette pop).
static void buildPalmFar(const twVegData::Rec& r, Tiles& tiles)
{
    std::mt19937 urng((unsigned)(r.seed * 16777216.0f));
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    const float H = std::max(3.0f, r.H);
    const float lean = std::min(1.0f, std::max(0.0f, r.l));
    const float cx = std::cos(r.la) * lean * H * 1.1f;
    const float cy = std::sin(r.la) * lean * H * 1.1f;
    const osg::Vec3 base(r.x, r.y, r.z);
    const float pseed = uni(urng);

    // Consume the same RNG draws as addTrunk (11 segments) so the frond parameters match the
    // near palm built by addPalmTree for the same record.
    for (int s = 0; s <= 11; ++s)
        (void)uni(urng);

    struct Frond { float len, az, elev, bend, bendPow, twist, roll, fseed, age, droopBase, curl; bool hanging; int idx; };
    std::vector<Frond> fronds;
    for (int f = 0; f < 18; ++f)
    {
        Frond q;
        q.idx = f;
        const float a = f / 17.0f;
        q.hanging = (f >= 16);
        const float len = (3.8f + 1.5f * twSmooth(0.0f, 0.45f, a)) * (0.88f + 0.24f * uni(urng));
        q.az = f * 2.39996f + (uni(urng) - 0.5f) * 0.4f;
        q.elev = q.hanging ? (-1.05f - (float)(f - 16) * 0.25f)
                           : (1.0f - 1.25f * std::pow(a, 0.8f) + (uni(urng) - 0.5f) * 0.3f);
        q.bend = q.hanging ? 0.35f : (0.55f + 1.15f * a + uni(urng) * 0.4f);
        q.bendPow = q.hanging ? 1.2f : (1.9f + uni(urng) * 0.5f);
        q.twist = (uni(urng) - 0.5f) * 0.45f;
        q.roll = (uni(urng) - 0.5f) * (q.hanging ? 0.4f : 0.9f);
        q.len = q.hanging ? len * 0.9f : len;
        (void)uni(urng);                                  // phase
        q.fseed = uni(urng);
        q.age = q.hanging ? 1.0f : a * 0.55f;
        q.droopBase = q.hanging ? 1.3f : (0.88f + 0.35f * a);
        q.curl = q.hanging ? 0.15f : 0.45f;
        fronds.push_back(q);
    }

    MeshBuilder& mesh = *tiles.at(r.x, r.y);

    // low-poly far stem: same radii as the near trunk, 5 rings (reference rows -0.03..1), no caps
    {
        const float burial = 0.9f;
        const int rows = 5;
        static const float rowT[5] = { 0.0f, 0.10f, 0.28f, 0.62f, 1.0f };
        const int sides = 5;
        const float trunkH = H + burial;
        std::vector<int> prev(sides, -1);
        for (int s = 0; s < rows; ++s)
        {
            const float t = rowT[s];
            osg::Vec3 center = base + osg::Vec3(cx * t * t, cy * t * t, -burial + trunkH * t);
            osg::Vec3 next = base + osg::Vec3(cx * (t + 0.06f) * (t + 0.06f),
                                              cy * (t + 0.06f) * (t + 0.06f),
                                              -burial + trunkH * (t + 0.06f));
            osg::Vec3 up = next - center;
            if (up.length2() < 1e-5f) up = osg::Vec3(0, 0, 1);
            up.normalize();
            osg::Vec3 right = up ^ osg::Vec3(0, 0, 1);
            if (right.length2() < 1e-5f) right = osg::Vec3(1, 0, 0);
            right.normalize();
            osg::Vec3 fwd = right ^ up;
            float radius = 0.155f + 0.045f * (1.0f - t) + 0.19f * std::exp(-std::max(0.0f, t * H) / 0.42f);
            radius *= 1.0f + 0.05f * std::sin(t * H * 1.7f) * (1.0f - t);
            radius += 0.07f * twSmooth(0.955f, 0.99f, t) - 0.1f * twSmooth(0.995f, 1.02f, t);
            radius *= 0.98f;
            const float y = center.z() - r.z;
            // colour = (palm H, per-palm seed, 0, height fraction): palm.frag's bark reads it
            const osg::Vec4 color(H, pseed, 0.0f, t);
            std::vector<int> ring((size_t)sides, -1);
            for (int k = 0; k < sides; ++k)
            {
                const float a = 2.0f * (float)M_PI * k / sides;
                osg::Vec3 n = right * std::cos(a) + fwd * std::sin(a);
                ring[(size_t)k] = mesh.addVertex(center + n * radius, n, color,
                                                 osg::Vec3((float)k / sides, y, 12.0f));
            }
            if (s > 0)
                for (int k = 0; k < sides; ++k)
                {
                    const int k2 = (k + 1) % sides;
                    mesh.addQuad(prev[(size_t)k], prev[(size_t)k2], ring[(size_t)k], ring[(size_t)k2]);
                }
            prev = ring;
        }
    }

    // far fronds: the same list minus 1/5/9/13, segs 3 cross 1 leafScale 1.15; matId patched to 13
    for (size_t fi = 0; fi < fronds.size(); ++fi)
    {
        const Frond& q = fronds[fi];
        if (q.idx == 1 || q.idx == 5 || q.idx == 9 || q.idx == 13) continue;
        const osg::Vec3 top = base + osg::Vec3(cx, cy, H);
        const float attachY = 0.32f - 0.5f * (q.idx / 17.0f);
        const osg::Vec3 origin = top + osg::Vec3(std::cos(q.az) * 0.14f, std::sin(q.az) * 0.14f, attachY);
        const size_t v0 = mesh.texcoords->size();
        addPinnateFrond(mesh, origin, q.az, q.elev, q.bend, q.bendPow, q.twist, q.roll, q.len,
                        3, 1, 0.2645f, 0.14f, 0.30f, 0.35f, 1.0f, 0.68f, 1.1f, 0.6f,
                        q.droopBase, 0.45f, q.curl, 0.045f, q.age, q.fseed, 0.2645f * q.len * 0.8f);
        for (size_t vi = v0; vi < mesh.texcoords->size(); ++vi)
            (*mesh.texcoords)[vi].z() = 13.0f;
    }
}

} // namespace twBroad

#endif
