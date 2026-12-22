// ============================================================================ M2: birds
//
// Port of the reference's src/world/wildlife/Birds.js (the file the reference actually uses; the
// old gulls.inc ported world/Gulls.js, an orphan with 18 anonymous soaring gulls). Reference
// population: 15 gulls (7 perched on the pier rails / the stilt hut / the moored boat, 4 loafing on
// the beach, 4 aloft over the bay), 4 terns, 9 pelicans (5 in a line skimming the swell, 2
// foragers that plunge-dive and float, 2 resting on the pier head) and 5 frigatebirds soaring high
// over the bay = 33 birds in 4 species.
//
// The behaviours follow Birds.js in shape: gulls perch facing the wind, flush when the walker comes
// within 7 m (11.2 m on the sand), take off and roam/circle; terns patrol a lane, hover, plunge and
// burst out; pelicans fly a closed loop in a line with the flap bout travelling down the formation
// (leader beats, the others answer a moment later), forage, twist into a dive, float and run back
// into the air; frigatebirds circle on motionless crooked wings.
//
// Rendering differs from the reference (one instanced draw): the 33 birds are tiny, so the mesh is
// built on the CPU each frame from the same procedural parts the reference shapes use -- a lofted
// body, head, bill (+ pouch), tail, wings (spread with a flap wave and a swept tip, or folded along
// the flank when perched) and legs -- into one dynamic geometry (one draw call, a few thousand
// triangles), lit in birds.frag with the same sky/sun/haze as the shorebirds.
//
// Not ported: perching re-settlement after a flush (flushed gulls roam and circle), the reference's
// BirdPose head/tail sub-poses, shadow-cascade casting, and the Windlife viewer-speed threat term
// (distance only). The 33 birds still log a full census through TW_LIFELOG.
//
// M2 N5: perching re-settlement is now ported in a simplified form: gulls (the 7 rail/roof perches
// and the 4 sand loafers) and the 2 pelicans on the T-head fly back to their own home perch after a
// flush / restlessness (reference Birds.js approach -> land -> perched; the reference picks any free
// perch, here each bird returns home). `TW_NOREST=1` restores the old "flushed birds roam forever"
// behaviour. `TW_BIRDS=0` (alias of TW_NOGULLS) drops the whole 33-bird flock.
#ifndef TW_BIRDS_INC
#define TW_BIRDS_INC

#include <osg/Geometry>
#include <osg/Geode>

namespace twBirds
{
static const int NGULL = 15, NTERN = 4, NPEL = 9, NFRIG = 5;
static const int NBIRD = NGULL + NTERN + NPEL + NFRIG;

enum Kind { B_GULL = 0, B_TERN = 1, B_PELICAN = 2, B_FRIGATE = 3 };
enum State
{
    S_FLY = 0, S_PERCH, S_TAKEOFF, S_CIRCLE, S_PATROL, S_HOVER, S_DIVE, S_UNDER,
    S_LINE, S_FORAGE, S_FLOAT, S_WTAKEOFF, S_APPROACH, S_LAND
};

struct Bird
{
    int kind = 0, state = 0, id = 0, slot = 0;
    float x = 0, y = 0, z = 0;       // local world; z is up
    float yaw = 0, pitch = 0, bank = 0;
    float speed = 9, vy = 0;
    float phase = 0, flapAmp = 0;
    float t = 0, timer = 0, seed = 0;
    // goals / circles / perches
    float gx = 0, gy = 10, gz = 0;
    float cx = 0, cy = 10, cz = 0, cr = 20, dir = 1, ct = 0, hx = 0, hz = 0;
    float px = 0, py = 0, pz = 0;
    // tern lane
    float lx0 = 0, lx1 = 0, lz = 0, lh = 10;
    // pelican float
    float floatYaw = 0;
    bool hidden = false;
    float alarm = 0;
    int canRest = 0;      // has a home perch (px, py, pz) to return to
};

struct Ctx
{
    Bird birds[NBIRD];
    int count = 0;
    osg::ref_ptr<osg::Geode> geode;
    osg::ref_ptr<osg::Geometry> geo;
    osg::ref_ptr<osg::Vec3Array> pos;
    osg::ref_ptr<osg::Vec4Array> col;
    osg::ref_ptr<osg::DrawElementsUInt> idx;
    bool ready = false;
};
static Ctx g_c;

static unsigned int g_rng = 11u * 7919u + 17u;
static inline float frand()
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (float)(g_rng & 0xFFFFFF) / 16777216.0f;
}
static inline float wrapPi(float a) { while (a > (float)M_PI) a -= 2.0f * (float)M_PI; while (a < -(float)M_PI) a += 2.0f * (float)M_PI; return a; }
static inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float sstep(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
static inline float approach(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

static float g_time = 0.0f;
static float g_windX = 0.6f, g_windY = 0.0f, g_windYaw = 0.0f;

// ---- pelican squad loop (Birds.js buildSquadPath, reference frame -> local) ----------------------
static const int SQUAD_N = 96;
static float g_sqX[SQUAD_N], g_sqZ[SQUAD_N], g_sqH[SQUAD_N], g_sqS[SQUAD_N];
static int g_sqN = 0;
static float g_sqLen = 1.0f;
static float g_sqLeader = 0.0f;
static float g_sqBeat = -100.0f, g_sqBeats = 0.0f, g_sqFlap = 3.0f;

static void buildSquad()
{
    g_sqN = 0;
    float acc = 0.0f;
    auto addP = [&](float refX, float refZ, float h)
    {
        if (g_sqN >= SQUAD_N) return;
        const float lx = -refX, ly = refZ;
        if (g_sqN > 0)
        {
            const float dx = lx - g_sqX[g_sqN - 1], dz = ly - g_sqZ[g_sqN - 1];
            acc += std::sqrt(dx * dx + dz * dz);
        }
        g_sqX[g_sqN] = lx; g_sqZ[g_sqN] = ly; g_sqH[g_sqN] = h; g_sqS[g_sqN] = acc;
        ++g_sqN;
    };
    auto leg = [&](float rx0, float rx1, float rz, float h, int n)
    {
        for (int i = 0; i <= n; ++i)
        {
            const float rx = rx0 + (rx1 - rx0) * (float)i / (float)n;
            const float rzz = rz + std::sin(i * 0.9f) * 3.0f;
            float hh = h;
            if (rzz < 45.0f) { const float u = (rx - 55.0f) / 11.0f; hh += 5.8f * std::exp(-u * u); }
            addP(rx, rzz, hh);
        }
    };
    leg(-210.0f, 230.0f, 16.0f, 1.1f, 30);
    for (int i = 1; i < 8; ++i)
    {
        const float a = -(float)M_PI * 0.5f + (float)i / 8.0f * (float)M_PI;
        addP(230.0f + std::cos(a) * 50.0f, 66.0f + std::sin(a) * 50.0f, 1.1f + i * 0.6f);
    }
    leg(230.0f, -210.0f, 116.0f, 5.0f, 22);
    for (int i = 1; i < 8; ++i)
    {
        const float a = (float)M_PI * 0.5f + (float)i / 8.0f * (float)M_PI;
        addP(-210.0f + std::cos(a) * 50.0f, 66.0f + std::sin(a) * 50.0f, 5.0f - i * 0.55f);
    }
    g_sqLen = (g_sqN > 1) ? g_sqS[g_sqN - 1] : 1.0f;
    if (g_sqLen < 1.0f) g_sqLen = 1.0f;
}

static void sampleSquad(float s, float& x, float& z, float& h, float& tx, float& tz)
{
    if (g_sqN < 2) { x = z = h = 0; tx = 0; tz = 1; return; }
    while (s < 0.0f) s += g_sqLen;
    while (s >= g_sqLen) s -= g_sqLen;
    int i = 0;
    while (i < g_sqN - 2 && g_sqS[i + 1] < s) ++i;
    const float a = g_sqS[i], b = g_sqS[i + 1];
    const float u = (b > a) ? clampf((s - a) / (b - a), 0.0f, 1.0f) : 0.0f;
    x = g_sqX[i] + (g_sqX[i + 1] - g_sqX[i]) * u;
    z = g_sqZ[i] + (g_sqZ[i + 1] - g_sqZ[i]) * u;
    h = g_sqH[i] + (g_sqH[i + 1] - g_sqH[i]) * u;
    tx = g_sqX[i + 1] - g_sqX[i]; tz = g_sqZ[i + 1] - g_sqZ[i];
    const float l = std::sqrt(tx * tx + tz * tz);
    if (l > 1e-5f) { tx /= l; tz /= l; } else { tx = 0; tz = 1; }
}

// ---- spray (Birds.js splash): droplets + dense spray + a little mist ----------------------------
static void splash(float x, float y, float z, float k)
{
    const int n1 = (int)(110.0f * k);
    for (int i = 0; i < n1; ++i)
    {
        const float a = frand() * 6.2831853f, rr = frand() * (1.6f + k * 1.5f);
        twSpray::emitOne(x + (frand() - 0.5f) * 0.3f, z + (frand() - 0.5f) * 0.3f, y + 0.05f,
                         std::cos(a) * rr, std::sin(a) * rr, 3.5f * std::sqrt(k) * (0.45f + frand() * 0.55f),
                         0.03f + 0.02f * k, 0.0f, 1.3f);
    }
    const int n2 = (int)(35.0f * k);
    for (int i = 0; i < n2; ++i)
    {
        const float a = frand() * 6.2831853f, rr = frand() * (0.9f + k);
        twSpray::emitOne(x + (frand() - 0.5f) * 0.25f, z + (frand() - 0.5f) * 0.25f, y + 0.05f,
                         std::cos(a) * rr, std::sin(a) * rr, 2.2f * std::sqrt(k) * (0.45f + frand() * 0.55f),
                         0.08f + 0.1f * k, 3.0f, 1.1f);
    }
    const int n3 = (int)(18.0f * k) + 2;
    for (int i = 0; i < n3; ++i)
        twSpray::emitOne(x, z, y + 0.05f, (frand() - 0.5f) * 0.8f, (frand() - 0.5f) * 0.8f,
                         0.2f + frand() * 0.4f, 0.12f + 0.25f * k, 1.0f, 3.0f);
}

// ---- steering -----------------------------------------------------------------------------------
static void steer(Bird& b, float tx, float ty, float tz, float speed, float turn, float dt)
{
    const float dx = tx - b.x, dz = tz - b.z;
    const float dh = std::sqrt(dx * dx + dz * dz);
    const float yawT = (dh > 0.05f) ? std::atan2(dx, dz) : b.yaw;
    float dy = wrapPi(yawT - b.yaw);
    const float mx = turn * dt;
    dy = clampf(dy, -mx, mx);
    b.yaw += dy;
    b.bank += (clampf(-dy / std::max(dt, 1e-3f) * 0.30f, -0.55f, 0.55f) - b.bank) * approach(2.2f, dt);
    b.speed += (speed - b.speed) * approach(1.3f, dt);
    float vyT = clampf((ty - b.y) * 0.65f, -3.2f, 3.2f);
    b.vy += (vyT - b.vy) * approach(1.6f, dt);
    b.x += std::sin(b.yaw) * b.speed * dt;
    b.z += std::cos(b.yaw) * b.speed * dt;
    // never fly into the island
    const float ground = islandHeight(b.x, b.z);
    const float minY = std::max(ground, 0.0f) + (ground > 0.5f ? 5.5f : 1.6f);
    float ny = b.y + b.vy * dt;
    if (ny < minY) { ny = minY; if (b.vy < 0.0f) b.vy *= 0.3f; }
    b.y = ny;
    b.pitch += (std::atan2(b.vy, std::max(b.speed, 1.0f)) * 0.8f - b.pitch) * approach(2.5f, dt);
}

static void flap(Bird& b, float freq, float amp, float dt)
{
    b.phase += 6.2831853f * freq * dt;
    b.flapAmp += (amp - b.flapAmp) * approach(3.5f, dt);
}

// ---- gull ---------------------------------------------------------------------------------------
static void newGullGoal(Bird& b)
{
    const float r = frand();
    if (r < 0.35f) { b.gx = -95.0f + frand() * 165.0f; b.gy = 6.0f + frand() * 14.0f; b.gz = -48.0f + frand() * 85.0f; }
    else if (r < 0.65f) { b.gx = -150.0f + frand() * 300.0f; b.gy = 5.0f + frand() * 5.0f; b.gz = -52.0f + frand() * 30.0f; }
    else { b.gx = -140.0f + frand() * 280.0f; b.gy = 8.0f + frand() * 24.0f; b.gz = -60.0f + frand() * 160.0f; }
    b.t = 20.0f + frand() * 20.0f;
}

// home-perch return helpers (defined after the state steps; forwarded here for stepGull/stepPelican)
static bool homeBusy(const Bird& b, bool viewerOn, const osg::Vec3& viewer, float flush);
static bool stepReturn(Bird& b, float dt, bool viewerOn, const osg::Vec3& viewer, float flush);

static void initGull(Bird& b, int i)
{
    b.kind = B_GULL; b.seed = frand() * 100.0f; b.speed = 8.0f + frand() * 3.0f;
    if (i < 7)
    {
        // 7 perched: 4 on the pier walkway rails, 2 on the T-head rails, 1 on the boat wheelhouse
        // roof (local frame; rail top = deck 2.30 + rail 0.95 + cap 0.0445, world.yaml RAIL_TOP)
        // The four walkway gulls sit on the landward stretch (z -36..-6): that is the stretch the
        // reference hero / beach camera sees on its left (the reference samples the rails every
        // ~6.5 m starting at the pier foot), so the "gull on the rail" of the hero frame is here.
        static const float P[7][3] = {
            { -56.30f, -36.0f, 3.2945f }, { -53.70f, -26.0f, 3.2945f },
            { -56.30f, -16.0f, 3.2945f }, { -53.70f, -6.0f, 3.2945f },
            { -58.50f, 39.75f, 3.2945f }, { -52.00f, 39.75f, 3.2945f },
            { -64.00f, 36.65f, 2.72f } };
        b.state = S_PERCH; b.px = P[i][0]; b.py = P[i][1]; b.pz = P[i][2];   // P = x, horizontal y, up
        b.x = b.px; b.z = b.py; b.y = b.pz; b.yaw = g_windYaw + (frand() - 0.5f) * 0.8f;
        b.timer = 25.0f + frand() * 110.0f; b.pitch = 0.10f;
        b.canRest = 1;
    }
    else if (i < 11)
    {
        // 4 loafing on the beach (reference x0 -38,-31,-35,-27 -> local +38,+31,+35,+27)
        static const float BX[4] = { 38.0f, 31.0f, 35.0f, 27.0f };
        const osg::Vec3 p = twBeachPoint(BX[i - 7] + (frand() - 0.5f) * 2.0f, 1.2f + frand() * 2.5f);
        b.state = S_PERCH; b.px = p.x(); b.py = p.y(); b.pz = islandHeight(p.x(), p.y());
        b.x = b.px; b.z = b.py; b.y = b.pz; b.yaw = g_windYaw + (frand() - 0.5f) * 0.8f;
        b.timer = 25.0f + frand() * 100.0f; b.pitch = 0.10f;
        b.canRest = 1;
    }
    else
    {
        b.state = S_FLY;
        b.x = -110.0f + frand() * 200.0f; b.z = -40.0f + frand() * 100.0f; b.y = 10.0f + frand() * 22.0f;
        b.yaw = frand() * 6.2831853f; b.t = 10.0f + frand() * 20.0f;
        newGullGoal(b);
    }
}

static void stepGull(Bird& b, float dt, bool viewerOn, const osg::Vec3& viewer)
{
    const float flush = (b.id >= 7 && b.id < 11) ? 11.2f : 7.0f;
    // The approach's "busy" radius is the reference's FLUSH[GULL] * 2.5 = 17.5 m for every gull
    // (Birds.js:584), not the wider sand flush distance.
    if (stepReturn(b, dt, viewerOn, viewer, 7.0f)) return;
    switch (b.state)
    {
    case S_PERCH:
    {
        // face into the wind in small shuffles; idle head; flush when the walker comes close
        const float dy = wrapPi(g_windYaw + 0.35f * std::sin(b.seed) - b.yaw);
        b.yaw += clampf(dy, -0.35f * dt, 0.35f * dt);
        b.flapAmp += (0.0f - b.flapAmp) * approach(6.0f, dt);
        b.bank += (0.0f - b.bank) * approach(4.0f, dt);
        b.timer -= dt;
        const float th = viewerOn ? (viewer - osg::Vec3(b.x, b.z, b.y)).length() : 1e9f;
        if (th < flush)
        {
            b.alarm += dt;
            if (b.alarm > 0.15f + (b.id % 5) * 0.07f)
            {
                b.state = S_TAKEOFF; b.t = 0.0f; b.alarm = 0.0f;
                const float away = std::atan2(b.x - viewer.x(), b.z - viewer.y());
                b.yaw = away + clampf(wrapPi(g_windYaw - away), -0.9f, 0.9f);
                b.speed = 4.5f; b.vy = 1.6f; b.pitch = 0.5f; b.flapAmp = 0.9f; b.phase = 0.3f;
                b.timer = tw_tune::g_v.birdRest ? (7.0f + frand() * 6.0f) : 26.0f;
            }
        }
        else if (b.timer <= 0.0f)
        {
            b.state = S_TAKEOFF; b.t = 0.0f;
            b.yaw = g_windYaw; b.speed = 4.5f; b.vy = 1.6f; b.pitch = 0.5f; b.flapAmp = 0.9f; b.phase = 0.3f;
            b.timer = tw_tune::g_v.birdRest ? (7.0f + frand() * 6.0f) : 26.0f;
        }
        else b.alarm = 0.0f;
        break;
    }
    case S_TAKEOFF:
    {
        b.t += dt;
        flap(b, 3.4f, 0.95f, dt);
        b.speed += (8.5f - b.speed) * approach(1.5f, dt);
        b.vy += (2.2f - b.vy) * approach(2.0f, dt);
        b.x += std::sin(b.yaw) * b.speed * dt; b.z += std::cos(b.yaw) * b.speed * dt;
        b.y += b.vy * dt;
        b.pitch += (0.45f - b.pitch) * approach(3.0f, dt);
        b.bank += (0.0f - b.bank) * approach(3.0f, dt);
        if (b.t > 1.1f) { b.state = S_FLY; b.t = 12.0f + frand() * 20.0f; newGullGoal(b); }
        break;
    }
    case S_FLY:
    {
        b.t -= dt;
        b.timer -= dt;
        if (b.timer <= 0.0f && b.canRest && tw_tune::g_v.birdRest)
        {
            if (!homeBusy(b, viewerOn, viewer, 7.0f))
            {
                b.state = S_APPROACH; b.t = 0.0f;
                break;
            }
            b.timer = 1.5f;
        }
        flap(b, 2.0f, 0.42f + 0.18f * std::sin(g_time * 0.6f + b.seed), dt);
        steer(b, b.gx, b.gy, b.gz, 9.0f, 1.0f, dt);
        const float d = std::sqrt((b.gx - b.x) * (b.gx - b.x) + (b.gz - b.z) * (b.gz - b.z));
        if (d < 12.0f || b.t <= 0.0f)
        {
            if (frand() < 0.35f)
            {
                b.state = S_CIRCLE;
                b.cx = b.x + (frand() - 0.5f) * 30.0f; b.cz = b.z + (frand() - 0.5f) * 30.0f;
                b.cy = b.y; b.cr = 14.0f + frand() * 14.0f; b.dir = (frand() < 0.5f) ? -1.0f : 1.0f;
                b.t = 10.0f + frand() * 20.0f;
            }
            else { b.state = S_FLY; newGullGoal(b); }
        }
        break;
    }
    case S_CIRCLE:
    {
        b.t -= dt;
        b.cy = std::min(b.cy + dt * 0.5f, 42.0f);
        const float ang = std::atan2(b.z - b.cz, b.x - b.cx) + b.dir * 0.6f;
        flap(b, 1.2f, 0.16f, dt);
        steer(b, b.cx + std::cos(ang) * b.cr, b.cy, b.cz + std::sin(ang) * b.cr, 8.0f, 1.3f, dt);
        if (b.t <= 0.0f) { b.state = S_FLY; b.t = 15.0f + frand() * 20.0f; newGullGoal(b); }
        break;
    }
    default: break;
    }
}

// ---- tern ---------------------------------------------------------------------------------------
static void initTern(Bird& b, int i)
{
    b.kind = B_TERN; b.seed = frand() * 100.0f; b.speed = 10.0f;
    // reference lane: x0 -150+i*30, x1 120+i*25 (ref) -> local x = -ref x; z = -10+i*18+rng*10
    b.lx0 = -(120.0f + i * 25.0f);
    b.lx1 = -(-150.0f + i * 30.0f);
    b.lz = -10.0f + i * 18.0f + frand() * 10.0f;
    b.lh = 8.0f + frand() * 4.0f;
    b.x = b.lx0 + (b.lx1 - b.lx0) * frand();
    b.z = b.lz; b.y = b.lh;
    b.yaw = (frand() < 0.5f) ? (float)M_PI * 0.5f : -(float)M_PI * 0.5f;
    b.state = S_PATROL; b.t = 4.0f + frand() * 8.0f; b.dir = 1.0f;
}

static void stepTern(Bird& b, float dt)
{
    switch (b.state)
    {
    case S_PATROL:
    {
        b.t -= dt;
        if (b.x > b.lx1) b.dir = -1.0f; else if (b.x < b.lx0) b.dir = 1.0f;
        steer(b, b.x + b.dir * 40.0f, b.lh + std::sin(g_time * 0.4f + b.seed) * 1.5f,
              b.lz + std::sin(g_time * 0.13f + b.seed * 2.0f) * 12.0f, 10.0f, 1.2f, dt);
        flap(b, 2.6f, 0.52f, dt);
        b.pitch += (0.18f - b.pitch) * approach(2.0f, dt);   // scanning the water
        if (b.t <= 0.0f) { b.state = S_HOVER; b.t = 1.5f + frand() * 2.5f; }
        break;
    }
    case S_HOVER:
    {
        // kite into the wind, fast shallow beats
        b.t -= dt;
        const float into = g_windYaw;
        steer(b, b.x + std::sin(into) * 10.0f, b.y, b.z + std::cos(into) * 10.0f, 5.5f, 1.8f, dt);
        b.x -= std::sin(b.yaw) * b.speed * dt * 0.85f;
        b.z -= std::cos(b.yaw) * b.speed * dt * 0.85f;
        flap(b, 4.2f, 0.62f, dt);
        b.pitch += (0.30f - b.pitch) * approach(3.0f, dt);
        if (b.t <= 0.0f)
        {
            if (frand() < 0.45f) { b.state = S_DIVE; b.t = 0.0f; }
            else { b.state = S_PATROL; b.t = 5.0f + frand() * 10.0f; }
        }
        break;
    }
    case S_DIVE:
    {
        // plunge: wings swept back, steep, straight down into the water
        b.t += dt;
        b.speed = std::min(14.0f, b.speed + 15.0f * dt);
        b.vy = -b.speed * 0.85f;
        b.x += std::sin(b.yaw) * b.speed * 0.3f * dt;
        b.z += std::cos(b.yaw) * b.speed * 0.3f * dt;
        b.y += b.vy * dt;
        b.pitch += (-1.1f - b.pitch) * approach(4.0f, dt);
        b.bank *= 0.9f;
        flap(b, 0.1f, 0.0f, dt);
        const float wh = twWaterQuery::heightAt(b.x, b.z);
        if (b.y < wh + 0.05f)
        {
            splash(b.x, wh, b.z, 0.35f);
            b.state = S_UNDER; b.t = 0.35f + frand() * 0.3f; b.hidden = true;
        }
        break;
    }
    case S_UNDER:
    {
        b.t -= dt; b.hidden = true;
        b.y = twWaterQuery::heightAt(b.x, b.z) - 0.3f;
        if (b.t <= 0.0f)
        {
            b.hidden = false;
            const float wh = twWaterQuery::heightAt(b.x, b.z);
            b.y = wh + 0.05f; b.speed = 4.0f; b.vy = 2.5f; b.pitch = 0.6f; b.flapAmp = 1.0f; b.phase = 0.3f;
            splash(b.x, wh, b.z, 0.15f);
            b.state = S_PATROL; b.t = 6.0f + frand() * 10.0f;
        }
        break;
    }
    default: break;
    }
}

// ---- pelican ------------------------------------------------------------------------------------
static void startForage(Bird& b, float cx, float cz)
{
    b.state = S_FORAGE;
    b.cx = cx; b.cz = cz;
    b.cy = 11.0f + frand() * 5.0f;
    b.cr = 25.0f + frand() * 20.0f;
    b.dir = (frand() < 0.5f) ? -1.0f : 1.0f;
    b.t = 15.0f + frand() * 25.0f;
}

static void initPelican(Bird& b, int i)
{
    b.kind = B_PELICAN; b.seed = frand() * 100.0f; b.speed = 11.0f;
    if (i < 5) { b.state = S_LINE; b.slot = i; }
    else if (i < 7)
    {
        startForage(b, -20.0f - (i - 5) * 60.0f, 35.0f + (i - 5) * 20.0f);
        b.x = b.cx + b.cr; b.z = b.cz; b.y = b.cy; b.yaw = (float)M_PI * 0.5f;
    }
    else
    {
        // 2 resting on the T-head rails
        b.state = S_PERCH; b.px = (i == 7) ? -61.2f : -48.8f; b.py = 39.75f; b.pz = 3.2945f;
        b.x = b.px; b.z = b.py; b.y = b.pz; b.yaw = g_windYaw + (frand() - 0.5f) * 0.6f;
        b.timer = 25.0f + frand() * 80.0f; b.pitch = 0.02f;
        b.canRest = 1;
    }
}

static void squadMember(Bird& b, float dt)
{
    const float gap = 2.9f + (b.slot % 2) * 0.4f;
    float s = g_sqLeader - b.slot * gap;
    while (s < 0.0f) s += g_sqLen;
    while (s >= g_sqLen) s -= g_sqLen;
    float x, z, h, tx, tz;
    sampleSquad(s, x, z, h, tx, tz);
    const float side = ((b.slot % 2) ? 1.0f : -1.0f) * std::min((float)b.slot, 1.0f) * 0.9f;
    const float wx = x - tz * side, wz = z + tx * side;
    const float wh = twWaterQuery::heightAt(wx, wz);
    const float wy = std::max(wh, 0.0f) * 0.8f + h + std::sin(g_time * 0.7f + b.slot) * 0.15f;
    b.yaw = std::atan2(tx, tz);
    b.x = wx; b.z = wz; b.y = wy;
    b.pitch = 0.02f + 0.05f * std::sin(g_time * 0.9f + b.slot);
    b.bank = 0.15f * std::sin(g_time * 0.5f + b.slot);
    // flap bout travelling down the line (leader beats, the others answer a moment later)
    const float since = g_time - g_sqBeat - b.slot * 0.38f;
    const bool beating = since > 0.0f && since < g_sqBeats / 2.6f;
    if (since > 0.0f && since < 0.1f) b.phase = 0.0f;
    b.phase += 6.2831853f * 2.6f * dt;
    b.flapAmp += ((beating ? 0.8f : 0.06f) - b.flapAmp) * approach(6.0f, dt);
}

static void stepPelican(Bird& b, float dt, bool viewerOn, const osg::Vec3& viewer)
{
    if (stepReturn(b, dt, viewerOn, viewer, 5.5f)) return;
    switch (b.state)
    {
    case S_LINE: squadMember(b, dt); break;
    case S_PERCH:
    {
        const float dy = wrapPi(g_windYaw + 0.3f * std::sin(b.seed) - b.yaw);
        b.yaw += clampf(dy, -0.25f * dt, 0.25f * dt);
        b.flapAmp += (0.0f - b.flapAmp) * approach(5.0f, dt);
        b.timer -= dt;
        const float th = viewerOn ? (viewer - osg::Vec3(b.x, b.z, b.y)).length() : 1e9f;
        if (th < 5.5f) b.alarm += dt; else b.alarm = 0.0f;
        if (b.alarm > 0.3f || b.timer <= 0.0f)
        {
            b.state = S_TAKEOFF; b.t = 0.0f; b.alarm = 0.0f;
            b.yaw = (th < 5.5f) ? std::atan2(b.x - viewer.x(), b.z - viewer.y()) : g_windYaw;
            b.speed = 4.0f; b.vy = 1.6f; b.pitch = 0.4f; b.flapAmp = 0.9f; b.phase = 0.3f;
            b.timer = tw_tune::g_v.birdRest ? (9.0f + frand() * 7.0f) : 26.0f;
        }
        break;
    }
    case S_TAKEOFF:
    {
        b.t += dt;
        flap(b, 2.8f, 0.95f, dt);
        b.speed += (10.0f - b.speed) * approach(1.6f, dt);
        b.vy += (2.6f - b.vy) * approach(2.0f, dt);
        b.x += std::sin(b.yaw) * b.speed * dt; b.z += std::cos(b.yaw) * b.speed * dt;
        b.y += b.vy * dt;
        b.pitch += (0.35f - b.pitch) * approach(2.5f, dt);
        if (b.t > 1.1f)
        {
            startForage(b, b.x + std::sin(b.yaw) * 40.0f, b.z + std::cos(b.yaw) * 40.0f);
        }
        break;
    }
    case S_FORAGE:
    {
        b.t -= dt;
        if (tw_tune::g_v.birdRest && b.canRest)
        {
            b.timer -= dt;
            if (b.timer <= 0.0f)
            {
                if (!homeBusy(b, viewerOn, viewer, 5.5f)) { b.state = S_APPROACH; b.t = 0.0f; break; }
                b.timer = 2.0f;
            }
        }
        const float ang = std::atan2(b.z - b.cz, b.x - b.cx) + b.dir * 0.5f;
        flap(b, 2.2f, 0.45f, dt);
        steer(b, b.cx + std::cos(ang) * b.cr, b.cy, b.cz + std::sin(ang) * b.cr, 10.0f, 1.0f, dt);
        b.pitch += (0.15f - b.pitch) * approach(1.5f, dt);
        if (b.t <= 0.0f)
        {
            if (frand() < 0.6f) { b.state = S_DIVE; b.t = 0.0f; }
            else startForage(b, -60.0f + frand() * 120.0f, 15.0f + frand() * 70.0f);
        }
        break;
    }
    case S_DIVE:
    {
        // tip over, wings swept back, straight down; splash at the water, float and drain the pouch
        b.t += dt;
        const float wh = twWaterQuery::heightAt(b.x, b.z);
        b.speed = std::min(17.0f, b.speed + 12.0f * dt);
        b.vy = -b.speed * std::min(0.9f, 0.3f + b.t * 1.2f);
        const float hh = std::max(b.speed * std::cos(std::asin(clampf(b.vy / std::max(b.speed, 1.0f), -0.95f, 0.0f))), 0.0f);
        b.x += std::sin(b.yaw) * hh * dt;
        b.z += std::cos(b.yaw) * hh * dt;
        b.y += b.vy * dt;
        const float gamma = std::asin(clampf(b.vy / std::max(b.speed, 1.0f), -0.95f, 0.0f));
        b.pitch += (gamma - b.pitch) * approach(3.0f, dt);
        b.bank += ((((b.id & 1) ? 1.0f : -1.0f) * 0.6f * sstep(3.5f, 1.0f, b.y - wh)) - b.bank) * approach(3.0f, dt);
        flap(b, 0.1f, 0.02f, dt);
        if (b.y < wh + 0.3f)
        {
            splash(b.x, wh, b.z, 1.0f);
            b.state = S_FLOAT; b.t = 0.0f; b.floatYaw = b.yaw; b.y = wh + 0.02f;
            b.pitch = 0.06f; b.bank = 0.0f; b.flapAmp = 0.0f; b.vy = 0.0f;
        }
        break;
    }
    case S_FLOAT:
    {
        b.t += dt;
        const float wh = twWaterQuery::heightAt(b.x, b.z);
        b.y += (wh + 0.02f - b.y) * approach(6.0f, dt);
        b.floatYaw += wrapPi(g_windYaw - b.floatYaw) * approach(0.3f, dt);
        b.yaw = b.floatYaw;
        b.pitch += ((0.08f + std::sin(g_time * 1.3f + b.id) * 0.04f) - b.pitch) * approach(3.0f, dt);
        b.bank += ((std::sin(g_time * 0.9f + b.id) * 0.05f) - b.bank) * approach(3.0f, dt);
        b.flapAmp += (0.0f - b.flapAmp) * approach(6.0f, dt);
        const float th = viewerOn ? (viewer - osg::Vec3(b.x, b.z, b.y)).length() : 1e9f;
        if (b.t > 10.0f + (b.id % 4) * 3.0f || th < 9.0f)
        {
            // run over the water, heavy beats, splashes from the feet and wing tips
            b.state = S_WTAKEOFF; b.t = 0.0f;
            b.yaw = g_windYaw + (frand() - 0.5f) * 0.6f;
            b.speed = 1.0f; b.vy = 0.0f; b.pitch = 0.3f; b.flapAmp = 0.8f; b.phase = 0.3f;
        }
        break;
    }
    case S_WTAKEOFF:
    {
        b.t += dt;
        const float wh = twWaterQuery::heightAt(b.x, b.z);
        b.speed = std::min(11.0f, b.speed + dt * 4.0f);
        flap(b, 2.6f, 1.0f, dt);
        b.x += std::sin(b.yaw) * b.speed * dt;
        b.z += std::cos(b.yaw) * b.speed * dt;
        const float lift = sstep(1.4f, 2.6f, b.t);
        b.vy = lift * 1.2f;
        b.y = std::max(b.y + b.vy * dt, wh + 0.12f);
        b.pitch += (0.10f * lift - b.pitch) * approach(3.0f, dt);
        const float prev = b.phase;
        b.phase += 6.2831853f * 2.6f * dt;
        if (lift < 0.9f && b.phase < prev) splash(b.x, wh, b.z, 0.12f);
        if (b.t > 3.0f) startForage(b, b.x + std::sin(b.yaw) * 50.0f, b.z + std::cos(b.yaw) * 50.0f);
        break;
    }
    default: break;
    }
}

// ---- frigatebird --------------------------------------------------------------------------------
static void initFrigate(Bird& b, int i)
{
    // reference circles (x,z,height): (-70,-170,120) (90,-260,160) (170,-110,95) (10,40,75) (-160,-60,135)
    static const float C[5][3] = {
        { 70.0f, -170.0f, 120.0f }, { -90.0f, -260.0f, 160.0f }, { -170.0f, -110.0f, 95.0f },
        { -10.0f, 40.0f, 75.0f }, { 160.0f, -60.0f, 135.0f } };
    b.kind = B_FRIGATE; b.seed = frand() * 100.0f; b.speed = 9.0f;
    b.state = S_CIRCLE;
    b.cx = b.hx = C[i][0]; b.cz = b.hz = C[i][1]; b.cy = C[i][2];
    b.cr = 35.0f + frand() * 35.0f;
    b.dir = (frand() < 0.5f) ? -1.0f : 1.0f;
    b.ct = frand() * 100.0f;
    const float ang = frand() * 6.2831853f;
    b.x = b.cx + std::cos(ang) * 40.0f; b.z = b.cz + std::sin(ang) * 40.0f; b.y = b.cy;
    b.yaw = ang; b.flapAmp = 0.04f; b.pitch = 0.06f; b.bank = 0.25f;
}

static void stepFrigate(Bird& b, float dt)
{
    if (b.state != S_CIRCLE) return;
    b.ct += dt;
    b.cx += (g_windX * 0.3f + (b.hx - b.cx) * 0.01f) * dt;
    b.cz += (g_windY * 0.3f + (b.hz - b.cz) * 0.01f) * dt;
    const float y = b.cy + std::sin(b.ct * 0.05f) * 20.0f;
    const float ang = std::atan2(b.z - b.cz, b.x - b.cx) + b.dir * 0.45f;
    steer(b, b.cx + std::cos(ang) * b.cr, y, b.cz + std::sin(ang) * b.cr, 9.0f, 0.8f, dt);
    b.flapAmp += (0.04f - b.flapAmp) * approach(2.0f, dt);
    b.phase += 6.2831853f * 0.2f * dt;
}

// ---- home-perch return (M2 N5) -------------------------------------------------------------------
// Reference: Birds.js "fly" picks a free perch (approach) and "land" descends onto it with a cubic
// Hermite curve; pelicans do the same out of "forage". This port keeps each bird's own home perch
// (px, py, pz, set in initGull/initPelican) and flies it back there: approach a point a few metres
// downwind and above the perch, then a short descending arc onto it. `flush` is the species'
// initiation distance (7 m rail gull / 11.2 m sand gull / 5.5 m pelican); the approach aborts while
// the walker is inside 2.5 x flush of the perch, exactly the reference's `busy` test.
static void startForage(Bird& b, float cx, float cz);

static bool homeBusy(const Bird& b, bool viewerOn, const osg::Vec3& viewer, float flush)
{
    if (!viewerOn) return false;
    return (viewer - osg::Vec3(b.px, b.py, b.pz)).length() < flush * 2.5f;
}

static bool stepReturn(Bird& b, float dt, bool viewerOn, const osg::Vec3& viewer, float flush)
{
    if (b.state == S_APPROACH)
    {
        b.t += dt;
        // 16 s of approach before giving up: a flushed gull can be 60-100 m from its perch when
        // its 7-13 s return timer expires, and the reference's approach leg is a long glide home.
        if (homeBusy(b, viewerOn, viewer, flush) || b.t > 16.0f)
        {
            if (b.kind == B_PELICAN)
                startForage(b, b.x + std::sin(b.yaw) * 40.0f, b.z + std::cos(b.yaw) * 40.0f);
            else
            {
                b.state = S_FLY; b.t = 12.0f + frand() * 12.0f; b.timer = 3.0f + frand() * 4.0f;
                newGullGoal(b);
            }
            return true;
        }
        const float ax = b.px + g_windX * 10.0f, az = b.py + g_windY * 10.0f;
        flap(b, 1.8f, 0.5f, dt);
        steer(b, ax, b.pz + 3.0f, az, 7.5f, 1.5f, dt);
        if (std::hypot(ax - b.x, az - b.z) < 4.0f)
        {
            b.state = S_LAND; b.t = 0.0f;
            b.gx = b.x; b.gy = b.y; b.gz = b.z;
        }
        return true;
    }
    if (b.state == S_LAND)
    {
        b.t += dt;
        const float T = 1.5f;
        const float s = clampf(b.t / T, 0.0f, 1.0f);
        b.x = b.gx + (b.px - b.gx) * s;
        b.z = b.gz + (b.py - b.gz) * s;
        b.y = b.gy + (b.pz - b.gy) * s + 0.25f * std::sin((float)M_PI * s);
        const float dx = b.px - b.x, dz = b.py - b.z;
        if (dx * dx + dz * dz > 0.04f) b.yaw += wrapPi(std::atan2(dx, dz) - b.yaw) * approach(7.0f, dt);
        b.pitch += ((0.25f * (1.0f - s) - 0.10f * s) - b.pitch) * approach(4.0f, dt);
        b.bank += (0.0f - b.bank) * approach(4.0f, dt);
        b.flapAmp += ((1.0f - 0.7f * s) - b.flapAmp) * approach(5.0f, dt);
        b.phase += 6.2831853f * 3.2f * dt;
        if (s >= 1.0f)
        {
            b.state = S_PERCH; b.x = b.px; b.z = b.py; b.y = b.pz;
            b.timer = 25.0f + frand() * 60.0f; b.alarm = 0.0f; b.flapAmp = 0.0f;
            b.pitch = (b.kind == B_PELICAN) ? 0.02f : 0.10f;
            b.speed = 8.0f; b.vy = 0.0f;
        }
        return true;
    }
    return false;
}

// ---- contact shadow blobs (M2 N5) ----------------------------------------------------------------
// Reference Birds.js does not feed ShadowBlobs (only crabs and sanderlings do). This extension adds
// the same blob shader for the birds that meet the ground: the 4 sand-loafing gulls get a contact
// blob; flying birds over the island below 6 m get a softer, height-faded sun shadow (the AO term
// fades out in the shader as the height rises). Rail / wheelhouse perches are skipped: their
// contact shadow belongs on the deck/roof, not on the terrain under the pier.
static void addShadowBlobs()
{
    if (!twShadowBlobs::enabled()) return;
    for (int i = 0; i < g_c.count; ++i)
    {
        const Bird& b = g_c.birds[i];
        if (b.hidden) continue;
        const float ground = islandHeight(b.x, b.z);
        const float alt = b.y - ground;
        if (b.state == S_PERCH)
        {
            if (std::fabs(alt) > 0.45f) continue;      // rail / wheelhouse perches
            const float r = (b.kind == B_PELICAN) ? 0.34f : ((b.kind == B_TERN) ? 0.13f : 0.20f);
            twShadowBlobs::add(b.x, b.z, r, std::max(alt, 0.10f), 0.58f, 3);
            continue;
        }
        // low fliers over the island / beach only: over water the shadow map on the sea does the job
        if (ground < 0.25f || alt < 0.35f || alt > 6.0f) continue;
        const float fade = sstep(6.0f, 1.5f, alt);       // 1 below 1.5 m -> 0 at 6 m
        if (fade <= 0.02f) continue;
        twShadowBlobs::add(b.x, b.z, 0.14f + 0.03f * alt, alt, 0.55f * fade, 3);
    }
}

// ---- mesh ---------------------------------------------------------------------------------------
struct Sp
{
    float L, span, R, chord, sweep, billLen, billH, tailLen, legLen, headR, headZ, stand;
    osg::Vec4 cBelly, cBack, cWing, cWingTip, cHead, cBill, cLeg, cTail, cCap, cThroat;
    int tail;   // 0 fan, 1 fork
};

static const Sp SP[4] = {
    // gull: 1.3 m wingspan, white body, grey mantle, black wingtips, yellow bill
    { 0.52f, 0.66f, 0.056f, 0.24f, 0.10f, 0.075f, 0.020f, 0.13f, 0.10f, 0.036f, 0.070f, 0.155f,
      {0.84f,0.84f,0.80f,1}, {0.50f,0.53f,0.58f,1}, {0.48f,0.51f,0.57f,1}, {0.030f,0.030f,0.036f,1},
      {0.86f,0.86f,0.83f,1}, {0.80f,0.60f,0.14f,1}, {0.70f,0.40f,0.32f,1}, {0.83f,0.83f,0.80f,1},
      {0.50f,0.53f,0.58f,1}, {0.84f,0.84f,0.80f,1}, 0 },
    // tern: smaller, slim grey-white wings, black cap, orange-red bill, forked tail
    { 0.34f, 0.42f, 0.038f, 0.14f, 0.09f, 0.080f, 0.014f, 0.17f, 0.05f, 0.027f, 0.042f, 0.085f,
      {0.84f,0.84f,0.81f,1}, {0.58f,0.62f,0.66f,1}, {0.62f,0.66f,0.70f,1}, {0.060f,0.060f,0.070f,1},
      {0.85f,0.85f,0.82f,1}, {0.82f,0.26f,0.09f,1}, {0.12f,0.10f,0.09f,1}, {0.85f,0.85f,0.82f,1},
      {0.030f,0.030f,0.036f,1}, {0.84f,0.84f,0.81f,1}, 1 },
    // pelican: 2.6 m wingspan, brown-grey body, pale head, long yellow-orange bill with pouch
    { 1.15f, 1.32f, 0.125f, 0.46f, 0.16f, 0.42f, 0.050f, 0.17f, 0.22f, 0.068f, 0.150f, 0.33f,
      {0.58f,0.56f,0.50f,1}, {0.38f,0.38f,0.36f,1}, {0.32f,0.32f,0.31f,1}, {0.050f,0.050f,0.055f,1},
      {0.82f,0.80f,0.70f,1}, {0.80f,0.56f,0.18f,1}, {0.26f,0.21f,0.16f,1}, {0.40f,0.40f,0.38f,1},
      {0.10f,0.09f,0.08f,1}, {0.78f,0.74f,0.62f,1}, 0 },
    // frigatebird: black, long angular swept wings, red throat, long forked tail
    { 0.90f, 1.10f, 0.074f, 0.36f, 0.38f, 0.14f, 0.026f, 0.34f, 0.04f, 0.045f, 0.095f, 0.095f,
      {0.032f,0.032f,0.038f,1}, {0.030f,0.030f,0.036f,1}, {0.032f,0.032f,0.038f,1}, {0.020f,0.020f,0.026f,1},
      {0.040f,0.040f,0.046f,1}, {0.16f,0.16f,0.18f,1}, {0.04f,0.04f,0.045f,1}, {0.030f,0.030f,0.036f,1},
      {0.035f,0.035f,0.040f,1}, {0.48f,0.065f,0.055f,1}, 1 }
};

static inline osg::Vec4 mixc(const osg::Vec4& a, const osg::Vec4& b, float t)
{
    return osg::Vec4(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t,
                     a.z() + (b.z() - a.z()) * t, 1.0f);
}

static inline void birdToWorld(const Bird& b, float x, float y, float z, osg::Vec3& out)
{
    const float cp = std::cos(b.pitch), sp = std::sin(b.pitch);
    const float y1 = y * cp - z * sp, z1 = y * sp + z * cp;
    const float cb = std::cos(b.bank), sb = std::sin(b.bank);
    const float x1 = x * cb + z1 * sb, z2 = -x * sb + z1 * cb;
    // Bird frame -> local world. The bird state keeps x/z horizontal and y UP (the simulation /
    // steer() convention); the mesh frame is x lateral, y forward, z up. So the world is
    // (x + right*x1 + fwd*y1, horizontalY + ..., up + z2) with forward = (sin yaw, cos yaw) and
    // right = (cos yaw, -sin yaw) in the horizontal (x, y) plane.
    const float cy = std::cos(b.yaw), sy = std::sin(b.yaw);
    out.set(b.x + x1 * cy + y1 * sy, b.z - x1 * sy + y1 * cy, b.y + z2);
}

struct MB
{
    osg::Vec3Array* P; osg::Vec4Array* C; osg::DrawElementsUInt* I;
    unsigned v(const osg::Vec3& p, const osg::Vec4& c)
    {
        P->push_back(p); C->push_back(c);
        return (unsigned)P->size() - 1;
    }
    void tri(unsigned a, unsigned b, unsigned c) { I->push_back(a); I->push_back(b); I->push_back(c); }
};

// One bird: lofted body, head, bill (+ pouch), tail, wings (spread/folded), legs. Local bird frame:
// x lateral (right), y forward, z up; body centre at the origin.
static void emitBird(MB& mb, const Bird& b)
{
    const Sp& s = SP[b.kind];
    const float L = s.L, R = s.R;
    auto V = [&](float x, float y, float z, const osg::Vec4& c) -> unsigned
    {
        osg::Vec3 w; birdToWorld(b, x, y, z, w);
        return mb.v(w, c);
    };
    const bool folded = (b.state == S_PERCH || b.state == S_FLOAT || b.state == S_WTAKEOFF);

    // ---- body: 5 rings x 4 points
    static const float BY[5] = { -0.48f, -0.26f, 0.00f, 0.28f, 0.48f };
    static const float BRX[5] = { 0.20f, 0.72f, 1.00f, 0.94f, 0.58f };
    static const float BRZ[5] = { 0.24f, 0.66f, 0.92f, 0.98f, 0.68f };
    static const float BZ[5] = { 0.02f, 0.00f, 0.01f, 0.03f, 0.06f };
    unsigned ring[5][4];
    for (int i = 0; i < 5; ++i)
    {
        const float y = BY[i] * L, rx = BRX[i] * R, rz = BRZ[i] * R, cz = BZ[i] * L;
        ring[i][0] = V(0.0f, y, cz + rz, s.cBack);
        ring[i][1] = V(rx, y, cz, mixc(s.cBack, s.cBelly, 0.55f));
        ring[i][2] = V(0.0f, y, cz - rz, s.cBelly);
        ring[i][3] = V(-rx, y, cz, mixc(s.cBack, s.cBelly, 0.55f));
    }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
        {
            const int j2 = (j + 1) & 3;
            mb.tri(ring[i][j], ring[i + 1][j], ring[i + 1][j2]);
            mb.tri(ring[i][j], ring[i + 1][j2], ring[i][j2]);
        }

    // ---- head (octahedron), bill, pouch
    const float hr = s.headR;
    const float hy0 = 0.48f * L + hr * 1.1f, hz0 = s.headZ;
    {
        const osg::Vec4 capC = (b.kind == B_TERN) ? s.cCap : s.cHead;
        const osg::Vec4 thrC = (b.kind == B_FRIGATE) ? s.cThroat : s.cHead;
        const unsigned hf = V(0.0f, hy0 + hr, hz0, s.cHead);
        const unsigned hb = V(0.0f, hy0 - hr, hz0, s.cHead);
        const unsigned ht = V(0.0f, hy0, hz0 + hr * 1.05f, capC);
        const unsigned hbo = V(0.0f, hy0, hz0 - hr * 0.95f, thrC);
        const unsigned hl = V(-hr * 0.9f, hy0, hz0, s.cHead);
        const unsigned hr2 = V(hr * 0.9f, hy0, hz0, s.cHead);
        mb.tri(hf, ht, hr2); mb.tri(hf, hr2, hbo); mb.tri(hf, hbo, hl); mb.tri(hf, hl, ht);
        mb.tri(hb, hr2, ht); mb.tri(hb, hbo, hr2); mb.tri(hb, hl, hbo); mb.tri(hb, ht, hl);

        const float bl = s.billLen, bh = s.billH;
        const float by0 = hy0 + hr * 0.85f, bz0 = hz0 - hr * 0.15f;
        const unsigned tip = V(0.0f, by0 + bl, bz0 - bh * 0.45f, s.cBill);
        const unsigned b0 = V(0.0f, by0, bz0 + bh, s.cBill);
        const unsigned b1 = V(bh * 0.7f, by0, bz0, s.cBill);
        const unsigned b2 = V(0.0f, by0, bz0 - bh, s.cBill);
        const unsigned b3 = V(-bh * 0.7f, by0, bz0, s.cBill);
        mb.tri(tip, b0, b1); mb.tri(tip, b1, b2); mb.tri(tip, b2, b3); mb.tri(tip, b3, b0);
        if (b.kind == B_PELICAN)
        {
            // the throat pouch hangs below the bill
            const osg::Vec4 pc = mixc(s.cBill, s.cBelly, 0.55f);
            const unsigned p0 = V(0.0f, by0 + 0.04f, bz0 - bh * 0.8f, pc);
            const unsigned p1 = V(0.0f, by0 + bl * 1.05f, bz0 - bh * 0.55f, pc);
            const unsigned p2 = V(0.0f, by0 + bl * 0.38f, bz0 - bh * 2.2f, pc);
            mb.tri(p0, p1, p2); mb.tri(p0, p2, b2);
        }
    }

    // ---- tail
    {
        const float ty = -0.48f * L, tz = 0.02f * L;
        const unsigned c0 = V(0.0f, ty, tz, s.cTail);
        const unsigned l0 = V(-R * 1.15f, ty - 0.02f * L, tz, s.cTail);
        const unsigned r0 = V(R * 1.15f, ty - 0.02f * L, tz, s.cTail);
        if (s.tail == 1)
        {
            // forked: two long streamers
            const unsigned lt = V(-R * 1.6f, ty - s.tailLen * 1.55f, tz + 0.01f * L, s.cTail);
            const unsigned rt = V(R * 1.6f, ty - s.tailLen * 1.55f, tz + 0.01f * L, s.cTail);
            const unsigned mid = V(0.0f, ty - s.tailLen * 0.65f, tz + 0.01f * L, s.cTail);
            mb.tri(c0, l0, lt); mb.tri(c0, lt, mid); mb.tri(c0, mid, rt); mb.tri(c0, rt, r0);
        }
        else
        {
            const unsigned lt = V(-R * 1.9f, ty - s.tailLen, tz + 0.01f * L, s.cTail);
            const unsigned rt = V(R * 1.9f, ty - s.tailLen, tz + 0.01f * L, s.cTail);
            const unsigned mid = V(0.0f, ty - s.tailLen * 0.85f, tz + 0.01f * L, s.cTail);
            mb.tri(c0, l0, lt); mb.tri(c0, lt, mid); mb.tri(c0, mid, rt); mb.tri(c0, rt, r0);
        }
    }

    // ---- wings
    if (folded)
    {
        // tucked along the flanks; the black primaries cross over the tail on the gulls / terns
        for (int sd = -1; sd <= 1; sd += 2)
        {
            const float sx = (float)sd;
            const unsigned a = V(sx * R * 0.85f, 0.16f * L, 0.10f * L, s.cWing);
            const unsigned b_ = V(sx * R * 0.78f, -0.12f * L, 0.06f * L, s.cWing);
            const unsigned c = V(sx * R * 0.38f, -0.42f * L, 0.07f * L, s.cWingTip);
            const unsigned a2 = V(sx * R * 0.98f, 0.14f * L, -0.10f * L, s.cWing);
            const unsigned b2 = V(sx * R * 0.90f, -0.14f * L, -0.03f * L, s.cWing);
            const unsigned c2 = V(sx * R * 0.42f, -0.46f * L, 0.02f * L, s.cWingTip);
            mb.tri(a, a2, b2); mb.tri(a, b2, b_);
            mb.tri(b_, b2, c2); mb.tri(b_, c2, c);
        }
    }
    else
    {
        // spread wings, 3 span segments; the flap wave lags toward the tip (the reference's bent
        // "M" is the dihedral + the lag); outer third is the black / dark tip
        const float cy = 0.12f * L;
        for (int sd = -1; sd <= 1; sd += 2)
        {
            const float sx = (float)sd;
            unsigned le[4], te[4];
            for (int k = 0; k < 4; ++k)
            {
                const float u = (float)k / 3.0f;
                const float ang = 0.10f + b.flapAmp * std::sin(b.phase - u * 0.75f);
                const float wx = sx * (R * 0.65f + std::cos(ang) * s.span * u);
                const float wz = 0.07f * L + std::sin(ang) * s.span * u;
                const float ch = s.chord * (1.0f - 0.76f * u * u);
                const float swp = -s.sweep * u * u;
                const osg::Vec4 cw = (u > 0.70f) ? mixc(s.cWing, s.cWingTip, 0.78f) : s.cWing;
                le[k] = V(wx, cy + 0.55f * ch + swp, wz, cw);
                te[k] = V(wx, cy - 0.45f * ch + swp, wz - 0.012f, (u > 0.70f) ? s.cWingTip : s.cWing);
            }
            for (int k = 0; k < 3; ++k)
            {
                mb.tri(le[k], le[k + 1], te[k + 1]);
                mb.tri(le[k], te[k + 1], te[k]);
            }
        }
    }

    // ---- legs (standing birds only; tucked in flight)
    if (folded && b.kind != B_FRIGATE)
    {
        for (int sd = -1; sd <= 1; sd += 2)
        {
            const float sx = (float)sd;
            const float lx = sx * R * 0.55f, ly = -0.05f * L;
            const float lz0 = -0.65f * R, lz1 = lz0 - s.legLen;
            const unsigned p0 = V(lx - 0.014f, ly, lz0, s.cLeg);
            const unsigned p1 = V(lx + 0.014f, ly, lz0, s.cLeg);
            const unsigned p2 = V(lx + 0.014f, ly + 0.03f * L, lz1, s.cLeg);
            const unsigned p3 = V(lx - 0.014f, ly + 0.03f * L, lz1, s.cLeg);
            mb.tri(p0, p1, p2); mb.tri(p0, p2, p3);
        }
    }
}

static void logCensus()
{
    int kindN[4] = { 0, 0, 0, 0 }, stateN[2] = { 0, 0 };
    for (int i = 0; i < g_c.count; ++i)
    {
        ++kindN[g_c.birds[i].kind];
        if (g_c.birds[i].state == S_PERCH || g_c.birds[i].state == S_FLOAT) ++stateN[0]; else ++stateN[1];
    }
    OSG_NOTICE << "[Tidewater] birds: " << g_c.count << " (" << kindN[0] << " gulls, " << kindN[1]
               << " terns, " << kindN[2] << " pelicans, " << kindN[3] << " frigatebirds), "
               << stateN[0] << " perched/resting, " << stateN[1] << " aloft, 1 dynamic draw" << std::endl;
}

static void create(osg::Group* parent)
{
    if (!parent || !tw_tune::g_v.showGulls) return;
    g_rng = 11u * 7919u + 17u;
    g_c.count = 0;
    for (int i = 0; i < NGULL; ++i) { Bird& b = g_c.birds[g_c.count]; b = Bird(); b.id = g_c.count; initGull(b, i); ++g_c.count; }
    for (int i = 0; i < NTERN; ++i) { Bird& b = g_c.birds[g_c.count]; b = Bird(); b.id = g_c.count; initTern(b, i); ++g_c.count; }
    for (int i = 0; i < NPEL; ++i) { Bird& b = g_c.birds[g_c.count]; b = Bird(); b.id = g_c.count; initPelican(b, i); ++g_c.count; }
    for (int i = 0; i < NFRIG; ++i) { Bird& b = g_c.birds[g_c.count]; b = Bird(); b.id = g_c.count; initFrigate(b, i); ++g_c.count; }
    buildSquad();

    g_c.pos = new osg::Vec3Array;
    g_c.col = new osg::Vec4Array;
    g_c.idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    g_c.pos->reserve(9000); g_c.col->reserve(9000); g_c.idx->reserve(12000);
    g_c.pos->setDataVariance(osg::Object::DYNAMIC);
    g_c.col->setDataVariance(osg::Object::DYNAMIC);
    g_c.geo = new osg::Geometry;
    g_c.geo->setUseDisplayList(false);
    g_c.geo->setUseVertexBufferObjects(false);
    g_c.geo->setVertexArray(g_c.pos.get());
    g_c.geo->setColorArray(g_c.col.get(), osg::Array::BIND_PER_VERTEX);
    g_c.geo->addPrimitiveSet(g_c.idx.get());
    twSetGeometryCullingActive(g_c.geo, false);
    g_c.geode = new osg::Geode;
    g_c.geode->setName("TwBirds");
    g_c.geode->addDrawable(g_c.geo.get());
    g_c.geode->setCullingActive(false);
    osg::StateSet* ss = g_c.geode->getOrCreateStateSet();
    osg::Program* p = createProgram("birds.vert", "birds.frag");
    if (p) ss->setAttributeAndModes(p, osg::StateAttribute::ON);
    applyCommonUniforms(ss);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
    ss->setRenderBinDetails(2, "RenderBin");
    parent->addChild(g_c.geode.get());
    g_c.ready = true;
    logCensus();
}

static void step(float dt, float time, bool viewerOn, const osg::Vec3& viewer)
{
    if (!g_c.ready) return;
    g_time = time;
    const float wa = tw_tune::g_v.windDir * (float)M_PI / 180.0f;
    g_windX = std::cos(wa); g_windY = std::sin(wa);
    g_windYaw = std::atan2(-g_windX, -g_windY);
    // pelican line: the leader flies the loop, the others follow in its track
    g_sqLeader += 11.0f * dt;
    if (g_sqLeader > g_sqLen) g_sqLeader -= g_sqLen;
    g_sqFlap -= dt;
    if (g_sqFlap <= 0.0f)
    {
        g_sqFlap = 5.0f + frand() * 7.0f;
        g_sqBeat = time;
        g_sqBeats = 3.0f + (float)(int)(frand() * 4.0f);
    }
    for (int i = 0; i < g_c.count; ++i)
    {
        Bird& b = g_c.birds[i];
        switch (b.kind)
        {
        case B_GULL: stepGull(b, dt, viewerOn, viewer); break;
        case B_TERN: stepTern(b, dt); break;
        case B_PELICAN: stepPelican(b, dt, viewerOn, viewer); break;
        default: stepFrigate(b, dt); break;
        }
    }
    addShadowBlobs();

    // rebuild the merged bird mesh (33 birds, a few thousand triangles: one dynamic upload per frame)
    g_c.pos->clear(); g_c.col->clear(); g_c.idx->clear();
    MB mb; mb.P = g_c.pos.get(); mb.C = g_c.col.get(); mb.I = g_c.idx.get();
    for (int i = 0; i < g_c.count; ++i)
    {
        const Bird& b = g_c.birds[i];
        if (b.hidden) continue;
        emitBird(mb, b);
    }
    g_c.pos->dirty(); g_c.col->dirty(); g_c.idx->dirty();
}

static void logBirds(FILE* f, float t)
{
    if (!f) return;
    std::fprintf(f, "# birds at t=%.2f (local frame; kind 0 gull 1 tern 2 pelican 3 frigate, state)\n", t);
    for (int i = 0; i < g_c.count; ++i)
    {
        const Bird& b = g_c.birds[i];
        std::fprintf(f, "bird,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%d\n", i, b.kind, b.state, b.x, b.y, b.z, b.yaw, b.hidden ? 1 : 0);
    }
}

} // namespace twBirds
#endif
