// ============================================================================ N8 deck / helm / boat
//
// The walk/swim/free-camera half of the player lives in player.inc; this file is the boat half of
// the reference's src/player/Player.js: deck mode (walking in the boat's own frame while it moves
// and rocks), the helm (driving through boat.inc's existing throttle/rudder/physics/wake), the
// helm/chase cameras, stepping ashore / jumping overboard, and the scripted test hooks.
//
// It is included AFTER boat.inc in tidewater_main.cpp: it needs both twPlayer (state + groundAt)
// and twBoat (pose + input). player.inc declares the functions it calls (namespace twBoatCtl).
//
// Boat frame (the reference's): +x starboard, +y up, +z forward (bow). deckPos is kept in that
// frame; position/yaw/camera are converted to the render-local frame with twBoat::localFromBoat /
// twBoat::boatFromLocal. Camera orientation uses the reference's half-stabilised boat base:
//   base = slerp(boatQ * yaw(PI), yawOnly(heading + PI), 0.55)
// and is applied to the reference's camera basis (-sin(yaw)cos(p), sin(p), -cos(yaw)cos(p)).
#ifndef TW_BOAT_CONTROLLER_INC
#define TW_BOAT_CONTROLLER_INC

#include <osg/Notify>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace twBoatCtl
{
using namespace twPlayer;

// ---- reference constants (Player.js:25-27, :72-90; BoatModel.js:154-162; Wheelhouse.js:23-24)
static const float kHelmReach = 0.75f;   // HELM_REACH
static const float kDeckRadius = 0.24f;  // DECK_RADIUS
static const float kDeckStep = 0.36f;    // DECK_STEP
static const float kDeckY = 0.35f;       // HullLines.deckY
static const float kHelmX = -0.55f;      // HOUSE.helmX
static const float kSeatZ = 0.22f;       // HOUSE.seatZ
static const osg::Vec3 kBoardPoint(0.0f, kDeckY, -1.75f);   // BoatModel.boardPoint
static const osg::Vec3 kHelmEye(-0.55f, 1.85f, 0.3f);       // BoatModel.helmEye
static const float kZAft = -3.9f, kZBow = 4.3f, kShell = 0.07f;

// ---- hull lines needed for the deck bounds and the exit points (HullLines.js:70-89)
static inline float sheerX(float t)
{
    if (t <= 0.42f) { const float a = 1.0f - t / 0.42f; return 1.45f - 0.17f * a * a; }
    const float s = (t - 0.42f) / 0.58f;
    return 1.45f * (1.0f - std::pow(s, 2.6f));
}
static inline float sheerY(float t)
{
    const float a = std::max(0.0f, 1.0f - t / 0.2f);
    return 0.98f + 0.62f * std::pow(t, 2.2f) + 0.04f * a * a;
}
static inline float tAtZ(float z) { return std::max(0.0f, std::min(1.0f, (z - kZAft) / 8.2f)); }
static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

// exitPoints (BoatModel.js:157-162): 3 z stations x 2 sides, at the sheer, 0.035 inside the cap.
static osg::Vec3 exitPoint(int zIndex, int side)
{
    static const float kZ[3] = { -3.0f, -2.0f, -1.2f };
    const float z = kZ[zIndex], t = tAtZ(z);
    return osg::Vec3((float)side * (sheerX(t) - 0.035f), sheerY(t) + 0.05f, z);
}

// ---- boat-frame deck colliders (BoatModel.js:322-380): console, helm seat, bench, hauler,
// bait barrel and the lobster traps. Axis-aligned in the boat frame, so no rotation needed.
struct DeckBox
{
    float x0, x1, y0, y1, z0, z1;
    bool walkable; const char* tag;
};
static const DeckBox kDeckBoxes[] = {
    { -1.10f,  1.10f, 0.35f, 1.40f,  0.98f,  1.45f, false, "console" },
    { -0.78f, -0.32f, 0.35f, 1.05f, -0.02f,  0.43f, false, "helmSeat" },
    {  0.65f,  1.07f, 0.35f, 0.82f,  0.075f, 0.825f, true, "bench" },
    { -1.20f, -0.80f, 0.35f, 1.54f, -0.70f, -0.37f, false, "hauler" },
    {  0.60f,  1.12f, 0.35f, 1.15f, -1.06f, -0.54f, false, "baitBarrel" },
    {  0.385f, 0.935f, 0.35f, 0.75f, -3.725f, -2.775f, true, "trap" },
    {  0.385f, 0.935f, 0.35f, 1.155f, -3.705f, -2.755f, true, "trapHi" },
    {  0.365f, 0.915f, 0.35f, 0.75f, -2.675f, -1.725f, true, "trap" },
    { -0.955f, -0.405f, 0.35f, 0.75f, -3.725f, -2.775f, true, "trap" },
};
static const int kDeckBoxCount = (int)(sizeof(kDeckBoxes) / sizeof(kDeckBoxes[0]));

// Deck ground: the sole (kDeckY), or the highest walkable box top under (x, z) no higher than
// maxY (Player.js:570-585).
static float deckGroundAt(float x, float z, float maxY)
{
    float g = kDeckY;
    for (int i = 0; i < kDeckBoxCount; ++i)
    {
        const DeckBox& c = kDeckBoxes[i];
        if (!c.walkable) continue;
        if (x < c.x0 || x > c.x1 || z < c.z0 || z > c.z1) continue;
        if (c.y1 <= maxY && c.y1 > g) g = c.y1;
    }
    return g;
}

// ---- camera helpers -----------------------------------------------------------------------
// Half-stabilised camera base orientation on the boat (Player.js:551-558).
static osg::Quat deckBase()
{
    const float heading = twBoat::heading();
    const osg::Quat qPi((float)M_PI, osg::Vec3(0, 1, 0));
    const osg::Quat qa = twBoat::quaternion() * qPi;
    const osg::Quat qb((float)M_PI + heading, osg::Vec3(0, 1, 0));
    osg::Quat base;
    base.slerp(0.55f, qa, qb);
    return base;
}
static inline osg::Vec3 refToLocal(const osg::Vec3& r) { return osg::Vec3(-r.x(), r.z(), r.y()); }
static inline osg::Vec3 localToRef(const osg::Vec3& l) { return osg::Vec3(-l.x(), l.z(), l.y()); }

// Apply the reference camera basis: view direction at (yawRel, pitch) in the boat base frame is
// (-sin(yaw)cos(p), sin(p), -cos(yaw)cos(p)); local = (-x, z, y).
static void setCamFromBase(osg::Camera* cam, const osg::Vec3& eyeLocal, const osg::Quat& base,
                           float yawRel, float pitch)
{
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const osg::Vec3 dirBoat(-std::sin(yawRel) * cp, sp, -std::cos(yawRel) * cp);
    const osg::Vec3 dirRef = base * dirBoat;
    const osg::Vec3 upRef = base * osg::Vec3(0.0f, 1.0f, 0.0f);
    const osg::Vec3 fwd = refToLocal(dirRef);
    const osg::Vec3 up = refToLocal(upRef);
    cam->setViewMatrixAsLookAt(osg::Vec3d(eyeLocal.x(), eyeLocal.y(), eyeLocal.z()),
                               osg::Vec3d(eyeLocal.x() + fwd.x(), eyeLocal.y() + fwd.y(),
                                          eyeLocal.z() + fwd.z()),
                               osg::Vec3d(up.x(), up.y(), up.z()));
}

static void syncBoatTelemetry()
{
    State& s = g_s;
    if (!twBoat::ready())
    {
        s.boatPos.set(0.0f, 0.0f, 0.0f);
        s.boatHeading = s.boatSpeed = s.boatThrottle = s.boatSteer = 0.0f;
        return;
    }
    s.boatPos = twBoat::posLocal();
    s.boatHeading = twBoat::heading();
    s.boatSpeed = twBoat::speed();
    s.boatThrottle = twBoat::throttle();
    s.boatSteer = twBoat::steer();
}

// ---- boarding / leaving -------------------------------------------------------------------

// nearBoat (Player.js:122-130): the boardPoint in the boat's frame, 4.2 m horizontally and 3.2 m
// vertically. local position of the board point = toLocal(boatQuat * boardPoint + boatPos).
static bool nearBoat()
{
    State& s = g_s;
    if (!twBoat::ready() || s.mode > 1) return false;
    const osg::Vec3 bp = twBoat::localFromBoat(kBoardPoint);
    const float d = std::hypot(bp.x() - s.position.x(), bp.y() - s.position.y());
    const float dy = std::fabs(bp.z() - s.position.z());
    return d < 4.2f && dy < 3.2f;
}

static void boardBoat()
{
    State& s = g_s;
    lockE();                    // Wave 14 (ux5): a double-tapped E must not chain into a 2nd action
    s.mode = 2;
    s.deckPos = kBoardPoint;
    s.deckVel.set(0.0f, 0.0f, 0.0f);
    s.deckYaw = s.yaw - (twBoat::heading() + (float)M_PI);   // keep looking where you looked
    s.deckGrounded = true;
    s.ashoreValid = false;
    s.ashoreT = 0.0f;
    s.ashoreGrace = 0.0f;
    s.velocity.set(0.0f, 0.0f, 0.0f);
    s.camYValid = false;
    s.bob = s.stepDist = 0.0f;
    s.prompt[0] = 0;
    s.position = twBoat::localFromBoat(s.deckPos);
    s.yaw = twBoat::heading() + (float)M_PI + s.deckYaw;
    OSG_NOTICE << "[Tidewater] player: board boat -> deck (deckPos " << s.deckPos
               << " deckYaw " << s.deckYaw << " yaw " << s.yaw << ")" << std::endl;
}

// takeHelm (Player.js:434-445). The port starts at the helm in FIRST person (the task's driving
// view); V toggles to the chase camera. (The reference UI default is 'third'; the bench shot sets
// it explicitly in bench().)
static void takeHelm()
{
    State& s = g_s;
    lockE();
    s.mode = 3;
    twBoat::beginDriving();
    s.camMode = 1;
    s.helmYaw = 0.0f;
    s.helmPitch = -0.05f;
    s.orbitYaw = twBoat::heading() + (float)M_PI;
    s.camInit = false;
    s.prompt[0] = 0;
    OSG_NOTICE << "[Tidewater] player: take helm -> boat mode (camera=helm, V toggles chase) at boat "
               << twBoat::positionRef() << " heading " << twBoat::heading() << std::endl;
}

// leaveHelm (Player.js:448-463): stand beside the seat, looking forward.
static void leaveHelm()
{
    State& s = g_s;
    lockE();
    twBoat::stopDriving();
    s.mode = 2;
    s.deckPos.set(kHelmX + 0.45f, kDeckY, kSeatZ - 0.1f);
    s.deckVel.set(0.0f, 0.0f, 0.0f);
    s.deckYaw = s.helmYaw;
    s.pitch = s.helmPitch;
    s.deckGrounded = true;
    s.ashoreValid = false;
    s.ashoreT = 0.0f;
    s.ashoreGrace = 0.0f;
    s.camYValid = false;
    s.prompt[0] = 0;
    s.position = twBoat::localFromBoat(s.deckPos);
    s.yaw = twBoat::heading() + (float)M_PI + s.deckYaw;
    OSG_NOTICE << "[Tidewater] player: leave helm -> deck (boat speed " << twBoat::speed()
               << " dockDist " << twBoat::distToDock() << ")" << std::endl;
}

// ashoreTarget (Player.js:519-546): look straight out from each rail exit point, at 0.9/1.4/2.0 m,
// for ground between a little below and 1.7 m above the rail; best = smallest height difference.
// Player's current feet in the boat frame (set by updateDeck; used to keep the chosen exit stable).
static osg::Vec3 g_deckP(0.0f, 0.0f, 0.0f);
static bool findAshore()
{
    State& s = g_s;
    const float water = s.waterMean;
    static int dbg = -1;
    if (dbg < 0) { const char* e = std::getenv("TW_BOATCTLDBG"); dbg = (e && e[0] && e[0] != '0') ? 1 : 0; }
    osg::Vec3 sx = twBoat::quaternion() * osg::Vec3(1.0f, 0.0f, 0.0f);   // boat +x in the world
    sx.y() = 0.0f;
    const float sl = std::sqrt(sx.x() * sx.x() + sx.z() * sx.z());
    if (sl > 1e-5f) { sx.x() /= sl; sx.z() /= sl; }
    else sx.set(1.0f, 0.0f, 0.0f);
    bool found = false;
    float bestScore = 1e9f;
    static const float kReach[3] = { 0.9f, 1.4f, 2.0f };
    for (int zi = 0; zi < 3; ++zi)
    {
        for (int side = -1; side <= 1; side += 2)
        {
            const osg::Vec3 ep = exitPoint(zi, side);
            const osg::Vec3 w = twBoat::worldRef(ep);
            const int sgn = side;
            for (int r = 0; r < 3; ++r)
            {
                const float reach = kReach[r];
                const osg::Vec3 outRef(w.x() + sx.x() * (float)sgn * reach, w.y(),
                                       w.z() + sx.z() * (float)sgn * reach);
                const osg::Vec3 outL = refToLocal(outRef);
                const float g = groundAt(outL.x(), outL.y(), outL.z() + 2.5f);
                const float up = g - w.y();
                if (dbg) OSG_NOTICE << "[Tidewater] ashore probe z=" << exitPoint(zi, 0).z()
                                    << " side=" << side << " reach=" << reach << " outL=" << outL
                                    << " g=" << g << " w.y=" << w.y() << " up=" << up
                                    << " water=" << water << std::endl;
                if (up > 1.7f || up < -1.2f || g < water - 0.3f) continue;
                // Prefer the rail exit nearest the player: the three z stations differ by only
                // ~0.01 m in height, so the raw |up| score ties within centimetres and the boat's
                // bob flips the "best" exit between z=-3 and z=-1.2 (1.8 m apart), which made the
                // deck prompt alternate between "E Step ashore" and "E Jump overboard" and broke
                // the scripted step-ashore (board test). s.position is the deck-local feet (set
                // above before the prompt block); the proximity term dominates those tiny height
                // differences and keeps the chosen exit stable while walking along the rail.
                const float prox = std::hypot(ep.x() - g_deckP.x(), ep.z() - g_deckP.z());
                const float score = std::fabs(up) + reach * 0.2f + prox * 0.35f;
                if (score < bestScore)
                {
                    bestScore = score;
                    s.ashoreOut = outL;
                    s.ashoreG = g;
                    s.ashoreEp = ep;
                    found = true;
                }
            }
        }
    }
    return found;
}

// exitBoat (Player.js:474-514): target = cached step-ashore spot; side != 0 = jump overboard.
static void exitBoat(bool ashore, int side = 0)
{
    State& s = g_s;
    lockE();
    if (s.mode == 3) twBoat::stopDriving();
    if (s.mode == 3 || s.mode == 2) twBoat::clearPlayerControl();
    if (twBoat::distToDock() < 14.0f && twBoat::speed() < 1.5f) twBoat::moorHere();
    s.prompt[0] = 0;

    if (ashore && s.ashoreValid)
    {
        // ashoreOut is the probe point (x, y, w.y); the feet go onto the ground height the probe
        // accepted (Player.js:495: position.set(best.out.x, best.g, best.out.z))
        s.position.set(s.ashoreOut.x(), s.ashoreOut.y(), s.ashoreG);
        s.mode = 0;
        s.grounded = true;
        s.velocity.set(0.0f, 0.0f, 0.0f);
        s.yaw = twBoat::heading() + (float)M_PI;
        OSG_NOTICE << "[Tidewater] player: step ashore -> walk at " << s.position
                   << " (boat speed " << twBoat::speed() << " dockDist " << twBoat::distToDock()
                   << ")" << std::endl;
    }
    else
    {
        const int sg = side ? side : 1;
        const osg::Vec3 w = twBoat::worldRef(osg::Vec3(2.2f * (float)sg, 0.0f, 0.0f));
        s.waterH = s.waterMean = twBoat::positionRef().y();
        s.position.set(-w.x(), w.z(), w.y() - 0.2f);
        s.mode = 1;                 // swim
        s.floating = true;
        s.velocity.set(0.0f, 0.0f, 0.0f);
        s.yaw = twBoat::heading() + (float)M_PI;
        // Audio: jumping in from the deck/boat is a 2 -> 1 / 3 -> 1 transition, which the main
        // audio edge detector (0 -> 1 wade-in) does not see; fire the splash here (the reference's
        // exitBoat calls audio.splash(0.8, position)). Wading in is still handled by the edge.
#ifdef TW_AUDIO_EVENTS_API
        tw_audio::playEvent("splash", 0.85f);
#endif
        OSG_NOTICE << "[Tidewater] player: jump overboard -> swim at " << s.position
                   << " (side " << sg << ", boat speed " << twBoat::speed() << ")" << std::endl;
    }
    s.ashoreValid = false;
    s.ashoreT = 0.0f;
    s.ashoreGrace = 0.0f;
    s.camYValid = false;
    s.camOff = 0.0f; s.camOffV = 0.0f;
    s.bob = s.stepDist = 0.0f;
}

// ---- updateDeck (Player.js:587-726) -------------------------------------------------------
static void updateDeck(float dt, osg::Camera* cam)
{
    State& s = g_s;
    if (!twBoat::ready()) { s.mode = 0; return; }
    float dx = 0.0f, dy = 0.0f;
    g_in.consumeLook(dx, dy);
    s.deckYaw -= lookDx(dx) * lookSens();
    s.pitch = clampf(s.pitch + lookDy(dy) * lookSens(), -PITCH_LIMIT, PITCH_LIMIT);

    // movement in the boat frame (the camera base looks along +z at deckYaw 0)
    const float sy = std::sin(s.deckYaw), cy = std::cos(s.deckYaw);
    osg::Vec3 wish(0.0f, 0.0f, 0.0f);
    if (g_in.down(K_W)) wish += osg::Vec3(sy, 0.0f, cy);
    if (g_in.down(K_S)) wish -= osg::Vec3(sy, 0.0f, cy);
    if (g_in.down(K_D)) wish += osg::Vec3(-cy, 0.0f, sy);
    if (g_in.down(K_A)) wish -= osg::Vec3(-cy, 0.0f, sy);
    if (wish.length2() > 0.0f) wish.normalize();
    const float speed = g_in.downShift() ? 2.6f : 1.6f;
    const float k = 1.0f - std::exp(-12.0f * dt);
    osg::Vec3& v = s.deckVel;
    v.x() += (wish.x() * speed - v.x()) * k;
    v.z() += (wish.z() * speed - v.z()) * k;
    if (s.deckGrounded && g_in.hit(K_SPACE)) { v.y() = 3.2f; s.deckGrounded = false; }
    v.y() -= 9.81f * dt;

    osg::Vec3& p = s.deckPos;
    const float oldX = p.x(), oldZ = p.z();
    p += v * dt;

    // walls: push out of the solid boxes you can not step onto (boat frame, axis aligned)
    for (int iter = 0; iter < 2; ++iter)
        for (int i = 0; i < kDeckBoxCount; ++i)
        {
            const DeckBox& c = kDeckBoxes[i];
            if (c.y1 <= p.y() + kDeckStep || c.y0 >= p.y() + HEIGHT) continue;
            const float cx = 0.5f * (c.x0 + c.x1), cz = 0.5f * (c.z0 + c.z1);
            const float ex = 0.5f * (c.x1 - c.x0) + kDeckRadius;
            const float ez = 0.5f * (c.z1 - c.z0) + kDeckRadius;
            const float ox = p.x() - cx, oz = p.z() - cz;
            if (std::fabs(ox) >= ex || std::fabs(oz) >= ez) continue;
            const float px = ex - std::fabs(ox), pz = ez - std::fabs(oz);
            if (px < pz)
            {
                const float sgn = ox != 0.0f ? (ox < 0.0f ? -1.0f : 1.0f)
                                             : ((oldX - cx) < 0.0f ? -1.0f : 1.0f);
                p.x() += sgn * px; v.x() = 0.0f;
            }
            else
            {
                const float sgn = oz != 0.0f ? (oz < 0.0f ? -1.0f : 1.0f)
                                             : ((oldZ - cz) < 0.0f ? -1.0f : 1.0f);
                p.z() += sgn * pz; v.z() = 0.0f;
            }
        }

    // stay inside the hull (bulwarks, plus a margin fore and aft)
    p.z() = clampf(p.z(), kZAft + kShell + kDeckRadius, 4.0f);
    const float halfIn = std::max(0.15f, sheerX(tAtZ(p.z())) - kShell - kDeckRadius);
    p.x() = clampf(p.x(), -halfIn, halfIn);

    const float g = deckGroundAt(p.x(), p.z(), p.y() + kDeckStep);
    if (p.y() <= g)
    {
        p.y() = g;
        if (v.y() < 0.0f) v.y() = 0.0f;
        s.deckGrounded = true;
    }
    else s.deckGrounded = (p.y() - g) < 0.04f;

    // footsteps on the deck (wood)
    const float moved = std::hypot(p.x() - oldX, p.z() - oldZ);
    if (s.deckGrounded)
    {
        s.bob += moved * 2.4f;
        s.stepDist += moved;
        if (s.stepDist > 0.6f)
        {
            s.stepDist = 0.0f;
            s.surface = 3;
            playStep();
        }
    }

    // world feet / heading from the deck state
    s.position = twBoat::localFromBoat(p);
    g_deckP = p;
    s.yaw = twBoat::heading() + (float)M_PI + s.deckYaw;
    s.velocity.set(0.0f, 0.0f, 0.0f);

    // prompts: take the helm, or step ashore / jump overboard at the rail
    const bool nearHelm = std::hypot(p.x() - kHelmX, p.z() - kSeatZ) < kHelmReach;
    s.ashoreT -= dt;
    if (s.ashoreT <= 0.0f)
    {
        s.ashoreT = 0.25f;
        const bool ok = (twBoat::speed() < 2.5f) ? findAshore() : false;
        if (ok)
        {
            s.ashoreValid = true;
            s.ashoreGrace = 0.60f;      // hold the cached exit across a single 0.25 s probe miss
        }
        else if (s.ashoreValid && s.ashoreGrace > 0.0f && twBoat::speed() < 2.0f
                 && std::hypot(p.x() - s.ashoreEp.x(), p.z() - s.ashoreEp.z()) < 1.3f)
        {
            // Wave 14 (ux5): the boat's bob can make one probe miss while the player is still
            // standing at a valid rail; without this grace the prompt flipped to "E Jump overboard"
            // for 0.25 s and a quick E jumped instead of stepping ashore.
            s.ashoreGrace -= 0.25f;
        }
        else
        {
            s.ashoreValid = false;
            s.ashoreGrace = 0.0f;
        }
    }
    if (nearHelm)
    {
        setPrompt("E Take the helm");
        if (ePressed()) { takeHelm(); return; }
    }
    else
    {
        bool atRail = false;
        if (s.ashoreValid && std::hypot(p.x() - s.ashoreEp.x(), p.z() - s.ashoreEp.z()) < 1.3f)
        {
            atRail = true;
            setPrompt("E Step ashore");
            if (ePressed()) { exitBoat(true); return; }
        }
        else
        {
            for (int zi = 0; zi < 3 && !atRail; ++zi)
                for (int side = -1; side <= 1; side += 2)
                {
                    const osg::Vec3 ep = exitPoint(zi, side);
                    if (std::hypot(p.x() - ep.x(), p.z() - ep.z()) < 1.3f) { atRail = true; break; }
                }
            if (atRail)
            {
                setPrompt("E Jump overboard");
                if (ePressed()) { exitBoat(false, p.x() >= 0.0f ? 1 : -1); return; }
            }
        }
    }

    // camera: eye above the feet, following the boat's motion and half its roll/pitch
    const osg::Vec3 eyeBoat(p.x(), p.y() + EYE + std::sin(s.bob) * 0.02f, p.z());
    const osg::Vec3 eyeLocal = twBoat::localFromBoat(eyeBoat);
    setCamFromBase(cam, eyeLocal, deckBase(), s.deckYaw, s.pitch);
    s.camY = eyeLocal.z();
}

// ---- updateBoat (Player.js:728-805) -------------------------------------------------------
static void updateBoat(float dt, osg::Camera* cam)
{
    State& s = g_s;
    if (!twBoat::ready()) { s.mode = 0; return; }
    float dx = 0.0f, dy = 0.0f;
    g_in.consumeLook(dx, dy);

    if (g_in.hit(K_V))
    {
        s.camMode = (s.camMode == 1) ? 0 : 1;
        OSG_NOTICE << "[Tidewater] player: boat camera -> "
                   << (s.camMode == 1 ? "helm (1st person)" : "chase (3rd person)") << std::endl;
    }
    if (!s.bench && ePressed())
    {
        leaveHelm();
        return;
    }

    // helm controls (reference Player.js:743-749): W 0.7 / shift+W 1.0, S -0.6, A left (+1), D right (-1)
    float throttle = 0.0f, steer = 0.0f;
    if (!s.bench)
    {
        if (g_in.down(K_W)) throttle = g_in.downShift() ? 1.0f : 0.7f;
        if (g_in.down(K_S)) throttle = -0.6f;
        if (g_in.down(K_A)) steer += 1.0f;
        if (g_in.down(K_D)) steer -= 1.0f;
        // Wave 14 (ux5): response multipliers. 1.0 reproduces the values above exactly (a no-op in
        // float arithmetic); the clamps only matter when the user raises them above 1.0.
        throttle = clampf(throttle * tw_tune::g_v.boatThrottle, -1.0f, 1.2f);
        steer = clampf(steer * tw_tune::g_v.boatSteer, -1.5f, 1.5f);
        twBoat::setPlayerControl(throttle, steer);
        setPrompt("E Leave helm  |  V camera");
    }

    // keep the player attached at the helm (for audio / water queries / the life viewer)
    s.position = twBoat::localFromBoat(kHelmEye);
    s.position.z() -= EYE;
    s.velocity.set(0.0f, 0.0f, 0.0f);

    if (s.camMode == 1)
    {
        // helm: first person at the wheel, head partially stabilised against roll/pitch
        s.helmYaw = clampf(s.helmYaw - lookDx(dx) * lookSens(), -2.2f, 2.2f);
        s.helmPitch = clampf(s.helmPitch + lookDy(dy) * lookSens(), -1.2f, 1.0f);
        const osg::Vec3 eyeLocal = twBoat::localFromBoat(kHelmEye);
        setCamFromBase(cam, eyeLocal, deckBase(), s.helmYaw, s.helmPitch);
        s.camY = eyeLocal.z();
    }
    else
    {
        // chase: orbit behind the boat; gently swings behind when moving (Player.js:769-802)
        s.orbitYaw -= lookDx(dx) * 0.003f * tw_tune::g_v.mouseSens;
        s.orbitPitch = clampf(s.orbitPitch - lookDy(dy) * 0.003f * tw_tune::g_v.mouseSens,
                              -0.05f, 1.2f);
        if (twBoat::speed() > 2.0f && std::fabs(dx) < 0.5f)
        {
            const float behind = twBoat::heading() + (float)M_PI;
            float d = behind - s.orbitYaw;
            d = std::atan2(std::sin(d), std::cos(d));
            s.orbitYaw += d * (1.0f - std::exp(-dt * 0.8f));
        }
        const osg::Vec3 targetRef = twBoat::worldRef(osg::Vec3(0.0f, 1.4f, 0.0f));
        const osg::Vec3 targetL = refToLocal(targetRef);
        const osg::Vec3 offRef(std::sin(s.orbitYaw) * std::cos(s.orbitPitch),
                               std::sin(s.orbitPitch),
                               std::cos(s.orbitYaw) * std::cos(s.orbitPitch));
        osg::Vec3 want = refToLocal(targetRef + offRef * s.orbitDist);
        want.z() = std::max(want.z(), s.waterH + 0.7f);
        if (!s.camInit) { s.camPos = want; s.camInit = true; }
        const float k = 1.0f - std::exp(-dt * tw_tune::g_v.chaseFollow);
        s.camPos += (want - s.camPos) * k;
        cam->setViewMatrixAsLookAt(osg::Vec3d(s.camPos.x(), s.camPos.y(), s.camPos.z()),
                                   osg::Vec3d(targetL.x(), targetL.y(), targetL.z()),
                                   osg::Vec3d(0.0, 0.0, 1.0));
        s.camY = s.camPos.z();
    }
}

// ---- bench shots: -View boatHelm / -Shot boatHelm, -View boatFish (Bench.js:154-176) ----------
static void bench(int which)
{
    State& s = g_s;
    twBoat::benchPose();
    s.freeCam = false;
    s.bench = which;
    s.velocity.set(0.0f, 0.0f, 0.0f);
    s.camYValid = false;
    s.camOff = 0.0f; s.camOffV = 0.0f;
    s.bob = s.stepDist = 0.0f;
    s.ashoreValid = false; s.ashoreT = 0.0f; s.ashoreGrace = 0.0f;
    s.surface = 3;
    if (which == 1)
    {
        // boatHelm: aboard at the helm, the reference's default chase camera (camMode 'third')
        s.mode = 3;
        s.camMode = 0;
        s.helmYaw = 0.0f; s.helmPitch = -0.05f;
        s.orbitYaw = twBoat::heading() + (float)M_PI;
        s.orbitPitch = 0.22f; s.orbitDist = 13.0f;
        s.camInit = false;
        s.pitch = -0.05f;
        s.position = twBoat::localFromBoat(kHelmEye);
        s.position.z() -= EYE;
        s.yaw = twBoat::heading() + (float)M_PI;
        OSG_NOTICE << "[Tidewater] player: bench boatHelm (boat at (30,0,150) heading 0.6, "
                   << "mode=boat, camera=chase 13 m behind)" << std::endl;
    }
    else
    {
        // boatFish: on deck at the boarding point, looking over the starboard side
        s.mode = 2;
        s.deckPos = kBoardPoint;
        s.deckVel.set(0.0f, 0.0f, 0.0f);
        s.deckYaw = (float)M_PI * 0.5f;
        s.pitch = -0.12f;
        s.deckGrounded = true;
        s.position = twBoat::localFromBoat(s.deckPos);
        s.yaw = twBoat::heading() + (float)M_PI + s.deckYaw;
        OSG_NOTICE << "[Tidewater] player: bench boatFish (boat at (30,0,150) heading 0.6, "
                   << "mode=deck, deckYaw=pi/2, pitch=-0.12)" << std::endl;
    }
    syncBoatTelemetry();
}

// ---- scripted test hooks: TW_BOARD_TEST / TW_HELM_TEST / TW_DRIVE_TEST ----------------------
// The script injects keys through the real input path (g_in.keys for held keys, g_in.hits for a
// one-shot press), so E/V/W/A/S/D go through exactly the same handlers as a human would.
//   TW_BOARD_TEST=1 (or TW_HELM_TEST=1): teleport to the pier-head edge by the boat, E -> deck,
//       walk to the helm (W+D), E -> helm (1st person), V -> chase, V -> helm, E -> deck,
//       walk to the port rail (S+D), E -> step ashore onto the pier (walk).
//   TW_DRIVE_TEST=1: the same boarding, then W ~2 s of throttle with a D rudder input, V chase /
//       V helm, E leave helm, S+A to the starboard rail, E -> jump overboard (swim).
// Capture frames (single --shot with TW_SEQ_START or TW_SEQ): see tmp/m2/player.md.
static int g_script = 0;        // 0 = unread, 1 = board/helm, 2 = drive, -1 = off
static int g_scriptFrame = 0;
static const int kBoardEndFrame = 348;
static const int kDriveEndFrame = 422;

static inline void scriptHold(int key, bool down)
{
    if (down) g_in.keys.insert(key);
    else g_in.keys.erase(key);
}
static inline void scriptTap(int key) { g_in.hits.insert(key); }

static void scriptTick()
{
    if (g_script == 0)
    {
        const char* b = std::getenv("TW_BOARD_TEST");
        const char* h = std::getenv("TW_HELM_TEST");
        const char* d = std::getenv("TW_DRIVE_TEST");
        if (d && d[0] && d[0] != '0') g_script = 2;
        else if ((b && b[0] && b[0] != '0') || (h && h[0] && h[0] != '0')) g_script = 1;
        else g_script = -1;
        g_scriptFrame = 0;
        if (g_script > 0)
            OSG_NOTICE << "[Tidewater] player script: " << (g_script == 2 ? "drive" : "board/helm")
                       << " test (TW_PLAYER_SCRIPT), end frame "
                       << (g_script == 2 ? kDriveEndFrame : kBoardEndFrame) << std::endl;
    }
    if (g_script < 0) return;
    const int f = g_scriptFrame++;
    State& s = g_s;
    if (f == 0 && s.mode == 0 && !s.freeCam)
    {
        // pier-head edge by the boat, looking at the boat's boarding point
        s.position.set(-61.4f, 35.6f, 2.30f);
        s.yaw = -1.86f;
        s.pitch = -0.08f;
        s.velocity.set(0.0f, 0.0f, 0.0f);
        s.grounded = true;
        s.camYValid = false;
        OSG_NOTICE << "[Tidewater] player script: teleported to pier head " << s.position
                   << " yaw " << s.yaw << std::endl;
        return;
    }
    // --- board: E at the boardPoint
    if (f == 8) scriptTap('e');                       // nearBoat -> boardBoat (deck)
    if (f == 12)                                       // face the bow, then walk W to the helm
    {
        s.deckYaw = 0.0f;
        s.yaw = twBoat::heading() + (float)M_PI;
        s.pitch = -0.06f;
        scriptHold('w', true);                         // straight up the cockpit to the helm seat
    }
    if (f == 88) scriptHold('w', false);
    if (f == 95) scriptTap('e');                       // nearHelm -> takeHelm (boat, helm camera)

    if (g_script == 1)
    {
        if (f == 125) scriptTap('v');                  // helm -> chase
        if (f == 150) scriptTap('v');                  // chase -> helm
        if (f == 155) scriptTap('e');                  // leave helm -> deck
        if (f == 158) { scriptHold('s', true); scriptHold('d', true); }   // to the port rail
        // walk aft along the port rail; the traps / hull stop the player about 0.5 m from the aft
        // exit point (-1.38, -3.0), which is the exit the step-ashore probe picks at the dock
        if (f == 312) { scriptHold('s', false); scriptHold('d', false); }
        if (f == 316) scriptTap('e');                  // step ashore -> walk on the pier
        if (f == 322) { scriptHold('w', true); }       // walk a few steps on the pier
        if (f == kBoardEndFrame - 4) { scriptHold('w', false); }
        return;
    }

    // --- drive: throttle, rudder, V, leave, walk to the starboard rail, jump overboard
    if (f == 100) scriptHold('w', true);               // throttle 0.7
    if (f == 150) scriptTap('v');                      // helm -> chase
    if (f == 170) scriptHold('d', true);               // steer right (heading decreases)
    if (f == 190) scriptTap('v');                      // chase -> helm
    if (f == 195) scriptHold('d', false);
    if (f == 230) scriptHold('w', false);              // idle
    if (f == 235) scriptTap('e');                      // leave helm -> deck
    if (f == 238) { scriptHold('s', true); scriptHold('a', true); }   // aft + starboard
    if (f == 385) { scriptHold('s', false); scriptHold('a', false); }
    if (f == 389) scriptTap('e');                      // starboard rail: jump overboard -> swim
    if (f == 396) { scriptHold('w', true); }           // swim a stroke
    if (f == kDriveEndFrame - 4) { scriptHold('w', false); }
}

} // namespace twBoatCtl
#endif // TW_BOAT_CONTROLLER_INC
