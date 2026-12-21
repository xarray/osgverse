// ============================================================================ local lights (M2 N1)
//
// CPU side of the reference's LocalLights (src/materials/LocalLights.js): a table of light sources
// (village / pier lanterns, path lights, lit windows, the fish-stand lantern and the boat's cabin /
// navigation lights), the 8 nearest to the camera packed into the shared uniform arrays every
// frame, and the handheld flashlight (L). The shading hook lives in shaderlib.inc
// (twLocalLights / twLocalDiffuse); the uniform objects are created in tidewater_main.cpp next to
// g_night and bound by applyCommonUniforms().
//
// Source positions are the reference's own, mapped into the port's z-up frame:
//   * pier walkway lamp posts, the entrance-arch lanterns and the T-head lamps come from the port's
//     own pier geometry (props_detail.inc twPierDetail: same X / DECK / bent table / lampPost
//     offsets), so the light sits exactly where the lantern glass is drawn;
//   * the plaza lamp and the three path lights are Village.js:253 / 487 (positions mapped with
//     twWorldX + islandHeight);
//   * the lit windows are derived from the village TWV1 asset itself: the glass vertices (the five
//     curtain tints, exactly the test village.inc's vdata() uses) are clustered into panes and the
//     lit ones (the same twVlgHash11 lit bit the shader uses) get a warm down/outward light;
//   * the fish-stand lantern is App.js:344-350 (STAND, local offset (-0.9, 1.85, 0.1));
//   * the boat lights are addBoatLights(): 6 hull-frame points following the boat's live pose.
// Per-kind intensity/range follow addVillageLights(): lantern 1.5 / range 11, pathLight 1.0 / 7,
// window 0.8 / 6 (the reference's source intensities are 5, 2.5, 1.0).

#ifndef TW_LOCAL_LIGHTS_INC
#define TW_LOCAL_LIGHTS_INC

namespace twLocal
{
struct Source
{
    osg::Vec3 pos;
    osg::Vec3 col;
    osg::Vec3 dir;
    float intensity, range, cosInner, cosOuter, flicker, phase;
    int kind;        // 0 lantern, 1 path, 2 window, 3 boat, 4 stand
    int boatIdx;     // -1 for static sources
};

static std::vector<Source> g_sources;
static bool g_inited = false;
static bool g_torchOn = false;
static bool g_flashPrimed = false;
static osg::Vec3 g_flashAim(0.0f, 0.0f, -1.0f);
static int g_lastCount = -1;
static bool g_lastFlash = false;
static float g_lastNight = -2.0f;
static float g_active = 0.0f;

static inline float twLocalSmooth(float x, float a, float b)
{
    float t = std::min(1.0f, std::max(0.0f, (x - a) / (b - a)));
    return t * t * (3.0f - 2.0f * t);
}

static void addSource(const osg::Vec3& pos, float r, float g, float b, float intensity, float range,
                      int kind, float flicker = 0.08f, const osg::Vec3& dir = osg::Vec3(0.0f, -1.0f, 0.0f),
                      float cosInner = -1.5f, float cosOuter = -2.0f, int boatIdx = -1)
{
    Source s;
    s.pos = pos; s.col = osg::Vec3(r, g, b); s.intensity = intensity; s.range = range;
    s.dir = dir; s.cosInner = cosInner; s.cosOuter = cosOuter; s.flicker = flicker;
    {
        const float h = std::sin(pos.x() * 12.9898f + pos.y() * 78.233f + pos.z() * 37.719f) * 43758.5453f;
        s.phase = (h - std::floor(h)) * 6.2831853f;
    }
    s.kind = kind; s.boatIdx = boatIdx;
    g_sources.push_back(s);
}

// The boat's six lights, in the reference hull frame (x right, y up, z forward); addBoatLights().
struct BoatDef { float x, y, z; float r, g, b; float intensity, range; int side; };
static const BoatDef g_boatDefs[6] = {
    {  0.00f, 2.24f,  0.42f, 1.00f, 0.84f, 0.62f, 0.9f, 5.5f, 0 },   // cabin dome
    { -0.45f, 1.50f,  1.12f, 0.45f, 0.75f, 1.00f, 0.12f, 2.2f, 0 }, // instrument glow
    {  0.47f, 3.45f, -0.47f, 1.00f, 0.06f, 0.03f, 1.4f, 8.0f, 1 },  // port (red)
    { -0.47f, 3.45f, -0.47f, 0.05f, 1.00f, 0.30f, 1.4f, 8.0f, -1 }, // starboard (green)
    {  0.00f, 3.97f, -0.50f, 1.00f, 0.95f, 0.85f, 1.2f, 8.0f, 0 },  // masthead (white)
    {  0.00f, 1.13f, -3.95f, 1.00f, 0.95f, 0.85f, 0.8f, 7.0f, 0 },  // stern (white)
};
static const int g_boatDefCount = 6;

static void init()
{
    g_inited = true;
    g_sources.clear();
    // TW_FLASH=1 starts with the handheld flashlight on (L toggles it at runtime).
    g_torchOn = tw_tune::g_v.flashlight;
    if (g_torchOn) OSG_NOTICE << "[Tidewater] flashlight on (TW_FLASH)" << std::endl;

    // ---------------------------------------------------------------- pier walkway lamps
    // props_detail.inc twPierDetail::add(): six lamp posts at lampBent {3,8,13,18,23,28}, armYaw =
    // -side*pi/2, h = 3.1; lane light = lampPost()'s lantern centre (base + arm * 0.60, z = h - 0.46).
    {
        const float X = twPierDetail::X, DECK = twPierDetail::DECK, HALF_W = twPierDetail::HALF_W;
        const std::vector<float>& bz = twPierDetail::bents();
        const int lastBent = (int)bz.size() - 1;
        static const int lampBent[6] = { 3, 8, 13, 18, 23, 28 };
        static const int lampSide[6] = { -1, 1, -1, 1, -1, 1 };
        for (int i = 0; i < 6; ++i)
        {
            if (lampBent[i] >= lastBent) continue;
            const float lx = X + lampSide[i] * (HALF_W - 0.10f);
            const float lz = bz[lampBent[i]] + 0.32f;
            const float armYaw = -lampSide[i] * 1.5707963f;
            const osg::Vec3 ax(std::cos(armYaw), std::sin(armYaw), 0.0f);
            const osg::Vec3 p = osg::Vec3(lx, lz, DECK) + ax * 0.60f + osg::Vec3(0.0f, 0.0f, 3.1f - 0.46f);
            addSource(p, 1.0f, 0.72f, 0.42f, 5.0f * 1.5f, 11.0f, 0);
        }
        // entrance-arch lanterns (Pier.js:360): two hanging under the beam, scale 0.9. The
        // reference hangs them on a 0.1 m chain (3 links, 0.09 m): the lantern centre / light is
        // 0.09 m below the hook, not at the hook (see props_detail.inc arch).
        {
            const float az = bz[0], by = DECK + 2.75f;
            for (int s = -1; s <= 1; s += 2)
            {
                const osg::Vec3 hook(X + s * (twPierDetail::PILE_OFF + 0.30f), az - 0.07f, by - 0.12f);
                const osg::Vec3 p = hook + osg::Vec3(0.0f, 0.0f, -0.09f + (-0.355f + 0.10f) * 0.9f);
                // Wave 16: the arch lanterns read 6.0 -> the sand pool at the foot of the steps
                // (440..620,1180..1260) is +8..10 over the reference; 5.2 brings it down without
                // touching the lantern glass itself (emissive is in wood.frag mat 3).
                addSource(p, 1.0f, 0.72f, 0.42f, 5.2f, 11.0f, 0);
            }
        }
        // T-head head lamps (Pier.js:614): two 3.1 m posts on the head deck
        {
            const float hx0 = twWorldX(48.0f), hx1 = twWorldX(62.0f);
            const float yawA[2] = { 2.3561945f, -2.3561945f };
            const osg::Vec3 base[2] = { osg::Vec3(hx0 + 0.55f, 39.45f, DECK),
                                        osg::Vec3(hx1 - 0.60f, 39.45f, DECK) };
            for (int i = 0; i < 2; ++i)
            {
                const osg::Vec3 ax(std::cos(yawA[i]), std::sin(yawA[i]), 0.0f);
                const osg::Vec3 p = base[i] + ax * 0.60f + osg::Vec3(0.0f, 0.0f, 3.1f - 0.46f);
                addSource(p, 1.0f, 0.72f, 0.42f, 5.0f * 1.5f, 11.0f, 0);
            }
        }
    }

    // ---------------------------------------------------------------- village plaza + path lights
    // Village.js:253 (plaza lampPost at ref x=44.3, z=-106.2, yaw -2.4, h=3.3) and Village.js:487
    // (three pathLight posts toward the upper houses). The port's baked village mesh does not carry
    // these fixtures (the 3.2 m footprint filter drops them); the lights are the reference's own
    // and land on the plaza / path surfaces.
    {
        const float xr = 44.3f, zr = -106.2f;
        const float xl = twWorldX(xr);
        const float gz = islandHeight(xl, zr);
        const float armYaw = -2.4f;
        const osg::Vec3 ax(std::cos(armYaw), std::sin(armYaw), 0.0f);
        addSource(osg::Vec3(xl, zr, gz) + ax * 0.60f + osg::Vec3(0.0f, 0.0f, 3.3f - 0.46f),
                  1.0f, 0.72f, 0.42f, 5.0f * 1.5f, 11.0f, 0);
        static const float pathRef[3][2] = { { 33.5f, -125.5f }, { 48.0f, -130.5f }, { 42.0f, -142.0f } };
        for (int i = 0; i < 3; ++i)
        {
            const float x = twWorldX(pathRef[i][0]), z = pathRef[i][1];
            addSource(osg::Vec3(x, z, islandHeight(x, z) + 0.99f), 1.0f, 0.70f, 0.40f,
                      2.5f, 7.0f, 1);
        }
        // Boardwalk path lights (Boardwalk.js:164-178, Village.js:98 lightEvery 70): the same
        // fixtures twBoardwalk builds; the first one is the lantern on the right edge of the walk
        // at ~5.6 m from the pier foot, whose warm pool on the sand is the reference's brightest
        // foreground feature in the night village view. 2.5 / 7 / pathLight as in the reference.
        for (const twBoardwalk::PathLight& p : twBoardwalk::pathLights())
            // Wave 16: 2.5 -> 2.3: the boardwalk lamp's sand pool measured 106,78,47 against the
            // reference's 86,65,42 around (900..1024, 944..1024).
            addSource(osg::Vec3(p.x, p.y, p.z), 1.0f, 0.70f, 0.40f, 2.3f, 7.0f, 1);
    }

    // ---------------------------------------------------------------- fish-stand lantern
    // App.js:344-350: STAND = (49.9, -74.6), yaw 1.45; local offset (-0.9, 1.85, 0.1) in the stall
    // frame (x right, z toward the customer), turned by its yaw; intensity 5 * 1.5, range 11.
    {
        const float sx = 49.9f, sz = -74.6f, yaw = 1.45f, lx = -0.9f, ly = 1.85f, lz = 0.1f;
        const float c = std::cos(yaw), sn = std::sin(yaw);
        const float xr = sx + lx * c + lz * sn, zr = sz - lx * sn + lz * c;
        const float x = twWorldX(xr);
        // Wave 16: 7.5 -> 6.0. The lamp is the only light on the sand below Joe's stall; at 7.5 the
        // pool read 99,74,44 vs 87,65,41 and the ice box / counter 41,28,14 vs 22,16,12. The lit
        // side wall's wood.frag night fill is scaled to match (lb x 3.1).
        addSource(osg::Vec3(x, zr, islandHeight(x, zr) + ly), 1.0f, 0.72f, 0.42f,
                  6.0f, 11.0f, 4);
    }

    // ---------------------------------------------------------------- lit windows from the TWV1 asset
    // Same test as village.inc vdata(): glass = wood chunk whose tint is one of the five curtain
    // colours; lit = the same twVlgHash11 bit (> 0.35). Vertices are clustered into panes (1.3 m),
    // the light sits 0.35 m outside the pane along its average normal (fallback: away from the
    // nearest house) and shines outward through a cone (addVillageLights' window case).
    int windows = 0;
    {
        std::string path = twAssetPath("village/twvillage.bin");
        if (!osgDB::fileExists(path)) path = g_cacheRoot + "village/twvillage.bin";
        FILE* fp = std::fopen(path.c_str(), "rb");
        std::vector<unsigned char> data;
        if (fp)
        {
            std::fseek(fp, 0, SEEK_END);
            long size = std::ftell(fp);
            std::fseek(fp, 0, SEEK_SET);
            data.resize((size_t)std::max(0L, size));
            if (!data.empty()) std::fread(data.data(), 1, data.size(), fp);
            std::fclose(fp);
        }
        if (data.size() > 16 && std::memcmp(data.data(), "TWV1", 4) == 0)
        {
            const unsigned char* base = data.data();
            size_t o = 4;
            auto u32 = [&](size_t& off) {
                unsigned v = 0; std::memcpy(&v, base + off, 4); off += 4; return v;
            };
            const unsigned chunkCount = u32(o), totalVerts = u32(o), totalIdx = u32(o);
            (void)totalIdx;
            struct Chunk { int mat; unsigned vOff, vCount; };
            std::vector<Chunk> chunks;
            for (unsigned i = 0; i < chunkCount; ++i)
            {
                unsigned nlen = base[o++];
                o += nlen;
                Chunk c; c.mat = (int)base[o++];
                c.vOff = u32(o); c.vCount = u32(o); u32(o); u32(o);
                chunks.push_back(c);
            }
            const size_t vtxStart = o;
            if (vtxStart + (size_t)totalVerts * 44 <= data.size())
            {
                const twVlgV::Palette& P = twVlgV::palette();
                struct Cluster { osg::Vec3 sumPos, sumNrm; int n; };
                std::vector<Cluster> cls;
                for (const Chunk& c : chunks)
                {
                    if (c.mat != 0) continue;
                    for (unsigned k = 0; k < c.vCount; ++k)
                    {
                        const unsigned vi = c.vOff + k;
                        if ((size_t)vi >= (size_t)totalVerts) break;
                        const float* f = (const float*)(base + vtxStart + (size_t)vi * 44);
                        const osg::Vec3 tint(f[6], f[7], f[8]);
                        float cbest = 1e9f;
                        for (int i = 0; i < 5; ++i)
                            cbest = std::min(cbest, twVlgDist(tint, P.curtains[i]));
                        if (cbest >= 0.035f) continue;
                        const float lit = twVlgHash11(tint.x() * 31.7f + tint.z() * 17.3f);
                        if (lit <= 0.35f) continue;
                        const osg::Vec3 pos(f[0], f[1], f[2]);
                        const osg::Vec3 nrm(f[3], f[4], f[5]);
                        int found = -1;
                        for (size_t q = 0; q < cls.size(); ++q)
                        {
                            if ((cls[q].sumPos / (float)cls[q].n - pos).length2() < 1.3f * 1.3f)
                            {
                                found = (int)q; break;
                            }
                        }
                        if (found < 0) { Cluster nc; nc.sumPos = pos; nc.sumNrm = nrm; nc.n = 1; cls.push_back(nc); }
                        else { cls[found].sumPos += pos; cls[found].sumNrm += nrm; cls[found].n++; }
                    }
                }
                for (const Cluster& c : cls)
                {
                    if (c.n < 3) continue;
                    const osg::Vec3 centre = c.sumPos / (float)c.n;
                    osg::Vec3 n = c.sumNrm; n.z() = 0.0f;
                    if (n.length2() < 0.09f)
                    {
                        int best = -1; float bd = 1e9f;
                        for (int h = 0; h < twVlgV::g_houseCount; ++h)
                        {
                            const float dx = twVlgV::g_houses[h].x - centre.x();
                            const float dy = twVlgV::g_houses[h].y - centre.y();
                            const float dd = dx * dx + dy * dy;
                            if (dd < bd) { bd = dd; best = h; }
                        }
                        if (best >= 0)
                            n.set(centre.x() - twVlgV::g_houses[best].x, centre.y() - twVlgV::g_houses[best].y, 0.0f);
                        else n.set(0.0f, 1.0f, 0.0f);
                    }
                    if (n.length2() < 1e-6f) n.set(0.0f, 1.0f, 0.0f);
                    n.normalize();
                    addSource(centre + n * 0.35f, 1.0f, 0.72f, 0.42f, 0.9f, 6.0f, 2, 0.0f,
                              n, 0.35f, -0.15f);
                    ++windows;
                }
            }
        }
    }

    // ---------------------------------------------------------------- boat lights
    for (int i = 0; i < g_boatDefCount; ++i)
    {
        const BoatDef& d = g_boatDefs[i];
        osg::Vec3 sideDir(0.0f, 0.0f, 0.0f);
        if (d.side > 0) sideDir.set(1.0f, 0.0f, 0.0f);
        else if (d.side < 0) sideDir.set(-1.0f, 0.0f, 0.0f);
        addSource(osg::Vec3(d.x, d.y, d.z), d.r, d.g, d.b, d.intensity, d.range, 3, 0.0f,
                  sideDir, d.side != 0 ? 0.25f : -1.5f, d.side != 0 ? -0.20f : -2.0f, i);
    }

    OSG_NOTICE << "[Tidewater] local lights: " << g_sources.size() << " sources (" << windows
               << " lit windows, " << g_boatDefCount << " boat, "
               << (g_sources.size() - windows - g_boatDefCount) << " lamps)" << std::endl;
}

bool toggleFlashlight()
{
    g_torchOn = !g_torchOn;
    g_flashPrimed = false;
    OSG_NOTICE << "[Tidewater] flashlight " << (g_torchOn ? "on" : "off") << std::endl;
    return g_torchOn;
}

// Called once per frame after the camera and twApplyAtmosphere(): packs the nearest lights and the
// flashlight into the shared uniform arrays.
static void update(osg::Camera* cam, float dt, float time)
{
    if (!g_inited) init();
    if (!g_localPos.valid() || !g_localCol.valid() || !g_localDir.valid() || !g_localCount.valid())
        return;
    if (!cam) return;
    float night = 0.0f;
    if (g_night.valid()) g_night->get(night);
    const bool enabled = tw_tune::g_v.localLights;
    const float strength = std::max(0.0f, tw_tune::g_v.localStrength);

    // ---- flashlight pose: a little right of and below the eye, lagging the view slightly
    const osg::Matrixd& vm = cam->getViewMatrix();
    const osg::Vec3 r((float)vm(0, 0), (float)vm(0, 1), (float)vm(0, 2));
    const osg::Vec3 u((float)vm(1, 0), (float)vm(1, 1), (float)vm(1, 2));
    const osg::Vec3 f((float)-vm(2, 0), (float)-vm(2, 1), (float)-vm(2, 2));
    const osg::Vec3d eyeD = cam->getInverseViewMatrix().getTrans();
    const osg::Vec3 eye((float)eyeD.x(), (float)eyeD.y(), (float)eyeD.z());
    if (!g_flashPrimed) { g_flashAim = f; g_flashPrimed = true; }
    const float lerpK = 1.0f - std::exp(-dt / 0.06f);
    g_flashAim = g_flashAim + (f - g_flashAim) * lerpK;
    if (g_flashAim.length2() > 1e-8f) g_flashAim.normalize();
    const osg::Vec3 flashPos = eye + r * 0.2f - u * 0.22f + f * 0.15f;

    const float flashOn = (g_torchOn && enabled) ? 1.0f : 0.0f;
    // faint against daylight (the reference's 0.08 + 0.92 * smooth(night, 0, 0.6))
    const float fk = 55.0f * (0.08f + 0.92f * twLocalSmooth(night, 0.0f, 0.6f));
    const osg::Vec3 flashCol(1.0f, 0.71f, 0.49f);
    const float kCosInner = 0.98769f;   // cos 9 deg
    const float kCosOuter = 0.81915f;   // cos 35 deg
    const float kFlashRange = 30.0f;

    int n = 0;
    if (flashOn > 0.5f)
    {
        g_localPos->setElement(0, osg::Vec4(flashPos.x(), flashPos.y(), flashPos.z(),
                                            kFlashRange * kFlashRange));
        g_localCol->setElement(0, osg::Vec4(flashCol.x() * fk, flashCol.y() * fk, flashCol.z() * fk,
                                            kCosInner));
        g_localDir->setElement(0, osg::Vec4(g_flashAim.x(), g_flashAim.y(), g_flashAim.z(),
                                            kCosOuter));
        n = 1;
    }
    if (::g_flashOn.valid()) ::g_flashOn->set(flashOn);
    if (::g_flashPos.valid()) ::g_flashPos->set(flashPos);
    if (::g_flashDir.valid()) ::g_flashDir->set(g_flashAim);
    if (::g_flashCol.valid()) ::g_flashCol->set(flashCol * fk);
    if (::g_flashCone.valid()) ::g_flashCone->set(osg::Vec2(kCosInner, kCosOuter));

    // ---- lamps: on from dusk (same ramp as the lantern glass), nearest first
    const float on = twLocalSmooth(night, 0.15f, 0.75f) * strength;
    if (on > 0.002f && enabled)
    {
        // boat lights follow the live hull pose: worldRef = quat * pRef + position, then toLocal
        bool boatReady = twBoat::g_b.ready;
        for (Source& s : g_sources)
        {
            if (s.boatIdx < 0) continue;
            if (!boatReady) { s.pos.set(0.0f, 0.0f, -1000.0f); continue; }
            const BoatDef& d = g_boatDefs[s.boatIdx];
            const osg::Vec3 pRef(d.x, d.y, d.z);
            const osg::Vec3 wRef = twBoat::g_b.quaternion * pRef + twBoat::g_b.position;
            s.pos = twBoat::toLocal(wRef);
            if (d.side != 0)
            {
                const osg::Vec3 sideRef((float)d.side, 0.0f, 0.0f);
                osg::Vec3 wd = twBoat::g_b.quaternion * sideRef;
                s.dir = twBoat::toLocal(wd);
                if (s.dir.length2() > 1e-8f) s.dir.normalize();
            }
        }
        // nearest 8 (slots left after the flashlight)
        const int slots = 8 - n;
        std::vector<int> order;
        order.reserve(g_sources.size());
        for (int i = 0; i < (int)g_sources.size(); ++i)
        {
            if (g_sources[i].intensity <= 1e-5f) continue;
            order.push_back(i);
        }
        std::vector<float> d2(g_sources.size(), 0.0f);
        for (int idx : order) d2[idx] = (g_sources[idx].pos - eye).length2();
        // partial selection: sort indices by distance (the table is ~50 entries, a full sort is
        // cheaper than maintaining a heap and runs in microseconds)
        std::sort(order.begin(), order.end(),
                  [&](int a, int b) { return d2[a] < d2[b]; });
        const float dCut = ((int)order.size() > slots && slots > 0)
                         ? std::sqrt(d2[order[slots]]) : 1e30f;
        for (int i = 0; i < slots && i < (int)order.size(); ++i)
        {
            const Source& s = g_sources[order[i]];
            const float dist = std::sqrt(d2[order[i]]);
            float fade = 1.0f;
            if (dCut < 1e29f)
            {
                // fade out the farthest selected lights as they approach the cut (no popping)
                const float t = std::min(1.0f, std::max(0.0f, (dCut - dist) / (dCut * 0.2f)));
                fade = t * t * (3.0f - 2.0f * t);
            }
            const float fl2 = (s.flicker > 0.0f)
                            ? 1.0f + s.flicker * std::sin(time * 9.0f + s.phase)
                                   * std::sin(time * 5.3f + s.phase * 0.37f) : 1.0f;
            const float k = s.intensity * on * fade * fl2;
            if (k <= 1e-4f) continue;
            const float r2 = s.range * s.range;
            g_localPos->setElement(n, osg::Vec4(s.pos.x(), s.pos.y(), s.pos.z(), r2));
            g_localCol->setElement(n, osg::Vec4(s.col.x() * k, s.col.y() * k, s.col.z() * k,
                                                s.cosInner));
            g_localDir->setElement(n, osg::Vec4(s.dir.x(), s.dir.y(), s.dir.z(), s.cosOuter));
            ++n;
        }
    }
    g_localCount->set(n);
    g_active = (float)n;
    if (n != g_lastCount || (flashOn > 0.5f) != g_lastFlash || std::fabs(night - g_lastNight) > 0.02f)
    {
        g_lastCount = n; g_lastFlash = flashOn > 0.5f; g_lastNight = night;
        OSG_NOTICE << "[Tidewater] localLights: " << n << " active (sources " << g_sources.size()
                   << ", flash " << (flashOn > 0.5f ? "on" : "off") << ", night " << night
                   << ", local " << (enabled ? "on" : "off") << ")" << std::endl;
    }
}
}  // namespace twLocal

#endif  // TW_LOCAL_LIGHTS_INC
