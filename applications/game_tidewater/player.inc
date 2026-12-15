// ============================================================================ first-person player
//
// Port of the reference's src/player/Player.js (walker / swimmer) and src/player/FlyCamera.js
// (free camera), with the input model of src/core/Input.js. Every constant below is copied from
// those files rather than tuned here: EYE = 1.62, walk 3.0 m/s, run 6.2 m/s, ground accel 14 / air
// 2.5, jump 4.6 m/s, gravity 9.81, swim 1.5 / 2.5 m/s, swim accel 1-exp(-dt*3), SWIM_DEPTH 1.35,
// STAND_DEPTH 1.1, look sensitivity 0.0022 rad per pixel, FlyCamera speed 8 m/s (x6 fast) with
// 1-exp(-dt*8) smoothing.
//
// N8 (M2): the walker now resolves against a collider world (colliders.inc: village houses, porches,
// sheds, boathouse, Joe's stand, pier rails/piles, beach props) and can board the boat:
//   walk/swim -> E near the boat's boardPoint -> deck (boat frame, rocks with the hull)
//   deck: walk to the helm seat (HELM_REACH 0.75) -> E -> boat (driving); E at the rail steps ashore
//   boat: W/S throttle, A/D rudder, V toggles helm (first person) / chase (third person), E stands up
// The deck/boat part of the state machine lives in boat_controller.inc (included after boat.inc
// because it needs both twPlayer and twBoat); the declarations are at the end of this header's
// state block. TW_COLLIDERS=0 restores the old terrain+boardwalk+pier ground and no capsule.
//
// The reference resolves movement against a collider list (village boxes, pier ladders, the boat's
// hull). The port's list is built from the same WorldLayout / Village / Pier / FishStand tables;
// big procedural rocks and the ladder climb are the two reference collider features still missing
// (see tmp/m2/player.md).
//
// The water height the swimmer uses. P10: this is no longer one scalar for the whole map -- a
// WaterQuery callback (water_query.inc) is installed, so wading depth, the swim threshold and the
// eye/surface relation all follow the surface that is drawn at the player's own (x, y): the FFT
// swell, the breaking wave under the body, and the run-up sheet at the waterline. The reference
// reads the same thing back from its GPU query a frame or two later; the CPU mirror has the same
// one-frame latency because the player is updated before the FFT arrays are rebuilt.
#ifndef TW_PLAYER_INC
#define TW_PLAYER_INC

// N8: footsteps are triggered here (at the walker's own stride); audio.inc's main-side fallback
// step clock checks this macro and stays quiet so a step never fires twice.
#define TW_STEP_FROM_PLAYER 1

#include <osg/Matrixd>
#include <osg/Vec3>
#include <osgGA/GUIEventHandler>
#include <osgViewer/GraphicsWindow>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

// N8: deck / boat state machine, defined in boat_controller.inc (after boat.inc). Declared at
// global scope because boat_controller.inc needs both twPlayer and twBoat and is included later.
namespace twBoatCtl
{
static bool nearBoat();
static void boardBoat();
static void updateDeck(float dt, osg::Camera* cam);
static void updateBoat(float dt, osg::Camera* cam);
static void scriptTick();
static void syncBoatTelemetry();
static void bench(int which);      // 1 = boatHelm (chase), 2 = boatFish (deck)
}

namespace twPlayer
{
// ---- reference constants (Player.js / FlyCamera.js / Input.js)
static const float EYE              = 1.62f;
static const float SWIM_EYE         = EYE * 0.1f;      // eyes above the float point while swimming
static const float RADIUS           = 0.30f;
static const float HEIGHT           = 1.75f;
static const float SWIM_DEPTH       = 1.35f;           // deeper than this -> swim
static const float STAND_DEPTH      = 1.10f;           // shallower than this -> walk again
static const float WALK_SPEED       = 3.0f;
static const float RUN_SPEED        = 6.2f;
static const float WADE_SLOW        = 0.42f;           // lerp(1, 0.42, wade)
static const float ACCEL_GROUND     = 14.0f;
static const float ACCEL_AIR        = 2.5f;
static const float JUMP_SPEED       = 4.6f;
static const float GRAVITY          = 9.81f;
static const float SWIM_SPEED       = 1.5f;
static const float SWIM_RUN_SPEED   = 2.5f;
static const float FLY_SPEED        = 8.0f;            // FlyCamera.speed
static const float FLY_RUN_MULT     = 6.0f;
static const float LOOK_SENS        = 0.0022f;         // rad per mouse pixel (Player and FlyCamera)
static const float PITCH_LIMIT      = 1.50f;           // Player.js clamp
static const float FLY_PITCH_LIMIT  = 1.55f;           // FlyCamera.js clamp
static const float EYE_SPRING       = 6.0f;            // Player.js camera-offset spring
static const float CROUCH_EYE_MULT  = 0.65f;           // local addition: C crouches on land

// Defined below; the input handler asks the player to toggle the free camera.
static void toggleFreeCam();

// WaterQuery (P10): returns the water surface height at a world (x, y). Installed by main().
typedef float (*WaterQueryFn)(float, float);
static WaterQueryFn g_waterQuery = 0;
static void setWaterQuery(WaterQueryFn fn) { g_waterQuery = fn; }

// ---------------------------------------------------------------------------- input
// Scripted key ids (TW_KEYS). Real key events and the script both drive the same state.
enum
{
    K_W = 0, K_A, K_S, K_D, K_SHIFT, K_SPACE, K_C, K_F, K_Q, K_E, K_V, K_COUNT
};

struct Input : public osgGA::GUIEventHandler
{
    std::set<int> keys;         // physical keys held (OSG key codes)
    std::set<int> hits;         // one-shot presses, consumed by hit()
    float lookX = 0.0f, lookY = 0.0f;   // accumulated look, in pixels, +x right and +y up
    bool mouseDown = false, rightDown = false;
    bool captured = false;      // click to capture, Esc releases (the local stand-in for pointer lock)
    bool haveLast = false;
    float lastX = 0.0f, lastY = 0.0f;
    bool yUp = true;            // mouse-Y orientation of the window (queried from the event adapter)

    // scripted timeline: "w:0-180,shift:0-180"
    struct Script { int key; int start; int end; };
    std::vector<Script> script;
    bool scriptDown[K_COUNT];
    float scriptLookX = 0.0f, scriptLookY = 0.0f;
    osg::ref_ptr<osgViewer::GraphicsWindow> windowRef;

    Input()
    {
        for (int i = 0; i < K_COUNT; ++i) scriptDown[i] = false;
    }

    static int codeOf(int id)
    {
        switch (id)
        {
        case K_W: return 'w';
        case K_A: return 'a';
        case K_S: return 's';
        case K_D: return 'd';
        case K_SHIFT: return osgGA::GUIEventAdapter::KEY_Shift_L;
        case K_SPACE: return osgGA::GUIEventAdapter::KEY_Space;
        case K_C: return 'c';
        case K_F: return 'f';
        case K_Q: return 'q';
        case K_E: return 'e';
        case K_V: return 'v';
        default: return 0;
        }
    }
    static int idOfName(const std::string& n)
    {
        if (n == "w") return K_W;
        if (n == "a") return K_A;
        if (n == "s") return K_S;
        if (n == "d") return K_D;
        if (n == "shift") return K_SHIFT;
        if (n == "space") return K_SPACE;
        if (n == "c" || n == "ctrl") return K_C;
        if (n == "f") return K_F;
        if (n == "q") return K_Q;
        if (n == "e") return K_E;
        if (n == "v") return K_V;
        return -1;
    }

    void loadScript(const char* text)
    {
        script.clear();
        if (!text || !text[0]) return;
        std::string s(text);
        size_t pos = 0;
        while (pos < s.size())
        {
            size_t comma = s.find(',', pos);
            std::string item = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            pos = (comma == std::string::npos) ? s.size() : comma + 1;
            while (!item.empty() && item[0] == ' ') item.erase(item.begin());
            size_t c = item.find(':');
            if (c == std::string::npos) continue;
            std::string name = item.substr(0, c);
            int a = 0, b = 0;
            if (std::sscanf(item.c_str() + c + 1, "%d-%d", &a, &b) != 2) continue;
            const int id = idOfName(name);
            if (id < 0) continue;
            Script sc = { id, a, b };
            script.push_back(sc);
        }
        OSG_NOTICE << "[Tidewater] player key script: " << script.size() << " entries" << std::endl;
    }

    void setLookScript(const char* text)
    {
        if (!text) return;
        float a = 0.0f, b = 0.0f;
        if (std::sscanf(text, "%f,%f", &a, &b) == 2) { scriptLookX = a; scriptLookY = b; }
        OSG_NOTICE << "[Tidewater] player look script: " << scriptLookX << "," << scriptLookY
                   << " px/frame" << std::endl;
    }

    // Called once per frame BEFORE the player update, with the deterministic frame number the
    // sequence capture uses.
    void beginFrame(int frame)
    {
        for (int i = 0; i < K_COUNT; ++i)
        {
            bool cur = false;
            for (size_t k = 0; k < script.size(); ++k)
                if (script[k].key == i && frame >= script[k].start && frame <= script[k].end)
                { cur = true; break; }
            if (cur && !scriptDown[i])
            {
                hits.insert(codeOf(i));
                if (i == K_F) toggleFreeCam();
            }
            scriptDown[i] = cur;
        }
        lookX += scriptLookX;
        lookY += scriptLookY;
    }

    void endFrame()
    {
        // hits are consumed by hit(); anything left is stale after a second
        if (hits.size() > 64) hits.clear();
    }

    bool realDown(int code) const
    {
        if (keys.count(code)) return true;
        if (code >= 'a' && code <= 'z' && keys.count(code - 32)) return true;
        return false;
    }
    bool down(int id) const
    {
        if (scriptDown[id]) return true;
        return realDown(codeOf(id));
    }
    bool downCtrl() const
    {
        return realDown(osgGA::GUIEventAdapter::KEY_Control_L)
            || realDown(osgGA::GUIEventAdapter::KEY_Control_R);
    }
    bool downShift() const
    {
        return down(K_SHIFT) || realDown(osgGA::GUIEventAdapter::KEY_Shift_R);
    }
    bool hit(int id)
    {
        const int c = codeOf(id);
        std::set<int>::iterator it = hits.find(c);
        if (it != hits.end()) { hits.erase(it); return true; }
        if (c >= 'a' && c <= 'z')
        {
            it = hits.find(c - 32);
            if (it != hits.end()) { hits.erase(it); return true; }
        }
        return false;
    }
    void consumeLook(float& dx, float& dy)
    {
        dx = lookX;
        dy = lookY;
        lookX = 0.0f;
        lookY = 0.0f;
    }

    static bool isLetter(int k, char c)
    {
        return k == c || k == (c - 32);
    }

    bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&) override
    {
        switch (ea.getEventType())
        {
        case osgGA::GUIEventAdapter::PUSH:
            if (ea.getButton() == osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON)
            {
                // Wave 14 (ux5): while the settings panel is open the mouse belongs to the panel
                // (it is a child window, so clicks on it never reach here); a click on the game
                // view must not grab the cursor behind it. A click grabs only when not captured
                // (Esc releases); clicking again no longer drops the capture by accident.
                if (tw_tune::panelVisible()) { captured = false; mouseDown = false; haveLast = false; return false; }
                mouseDown = true;
                if (!captured)
                {
                    captured = true;        // click captures; Esc releases
                    if (windowRef.valid()) windowRef->setCursor(osgViewer::GraphicsWindow::NoCursor);
                }
                haveLast = false;
                return false;
            }
            if (ea.getButton() == osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON)
            {
                rightDown = true;
                haveLast = false;
                return false;
            }
            break;
        case osgGA::GUIEventAdapter::RELEASE:
            if (ea.getButton() == osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON) mouseDown = false;
            if (ea.getButton() == osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON) rightDown = false;
            break;
        case osgGA::GUIEventAdapter::MOVE:
        case osgGA::GUIEventAdapter::DRAG:
            if (captured || mouseDown || rightDown)
            {
                if (tw_tune::panelVisible()) { haveLast = false; break; }
                yUp = (ea.getMouseYOrientation() == osgGA::GUIEventAdapter::Y_INCREASING_UPWARDS);
                const float x = ea.getX(), y = ea.getY();
                if (haveLast)
                {
                    const float dx = x - lastX;
                    const float dy = yUp ? (y - lastY) : (lastY - y);
                    // ignore the 3000 px jump a GUI adapter sends when the pointer is warped/wakes
                    if (std::fabs(dx) < 250.0f && std::fabs(dy) < 250.0f)
                    {
                        lookX += dx;
                        lookY += dy;
                    }
                }
                lastX = x; lastY = y; haveLast = true;
            }
            break;
        case osgGA::GUIEventAdapter::KEYDOWN:
        {
            const int k = ea.getKey();
            if (k == osgGA::GUIEventAdapter::KEY_Escape)
            {
                captured = false;
                haveLast = false;
                if (windowRef.valid()) windowRef->setCursor(osgViewer::GraphicsWindow::LeftArrowCursor);
                return false;
            }
            if (!keys.count(k))
            {
                hits.insert(k);
                if (isLetter(k, 'f')) toggleFreeCam();
            }
            keys.insert(k);
            return false;      // other handlers (panel hotkey, F12) keep seeing the event
        }
        case osgGA::GUIEventAdapter::KEYUP:
            keys.erase(ea.getKey());
            break;
        default:
            break;
        }
        return false;
    }
};

// One input handler for the whole app. It is heap allocated because the viewer's event-handler
// list owns a reference to it; a static object would be destroyed twice (once by the viewer, once
// at static destruction).
static osg::ref_ptr<Input> g_inputStore = new Input;
static Input& g_in = *g_inputStore;

static void attach(osgViewer::Viewer& viewer)
{
    viewer.addEventHandler(g_inputStore.get());
}

// ---------------------------------------------------------------------------- Wave 14 (ux5) feel
// All neutral by default: mouseSens 1.0, invert off, eyeSpring 6.0, boat throttle/steer 1.0 and
// chase follow 6.0 reproduce LOOK_SENS / EYE_SPRING / 0.003 / exp(-dt*6) exactly, so a default
// session (and every --shot) is numerically unchanged.
static inline float lookSens() { return LOOK_SENS * tw_tune::g_v.mouseSens; }
static inline float lookDx(float dx) { return tw_tune::g_v.invertX ? -dx : dx; }
static inline float lookDy(float dy) { return tw_tune::g_v.invertY ? -dy : dy; }
static inline float eyeSpring() { return tw_tune::g_v.eyeSpring; }
// Short E lock: a single key press that changes mode (board / helm / leave helm / ashore / jump)
// arms a 0.3 s window in which further E presses are consumed and ignored, so a double-tap or a
// held E can never chain two transitions (board then immediate jump overboard, helm then leave).
static float g_eLock = 0.0f;
static inline void lockE() { g_eLock = 0.30f; }
static inline bool ePressed()
{
    const bool h = g_in.hit(K_E);       // always consume, even while locked
    return h && g_eLock <= 0.0f;
}
// Drop mouse capture (panel opened, Esc, focus loss): the cursor comes back so the panel is usable.
static void releaseMouse()
{
    g_in.captured = false;
    g_in.mouseDown = false;
    g_in.rightDown = false;
    g_in.haveLast = false;
    if (g_in.windowRef.valid())
        g_in.windowRef->setCursor(osgViewer::GraphicsWindow::LeftArrowCursor);
}

// ---------------------------------------------------------------------------- state
struct State
{
    osg::Vec3 position;      // feet
    osg::Vec3 velocity;
    float yaw = (float)M_PI;
    float pitch = -0.05f;
    int mode = 0;            // 0 walk, 1 swim, 2 deck, 3 boat (helm)
    int surface = 0;         // last footstep surface: 0 sand 1 wetsand 2 grass 3 wood 4 rock 5 water
    bool grounded = false;
    float bob = 0.0f, stepDist = 0.0f;
    float camOff = 0.0f, camOffV = 0.0f;
    float camY = 0.0f;
    bool camYValid = false;
    float waterH = 0.0f, waterMean = 0.0f;
    bool waterMeanValid = false;
    bool floating = true;
    float wade = 0.0f;
    bool crouch = false;
    float crouchAmt = 0.0f;      // eased 0..1 so C does not snap the eye down

    // ---- N8: deck / boat (Player.js:72-90, :560-805)
    int camMode = 0;             // boat: 0 chase (third person), 1 helm (first person)
    int bench = 0;               // 0 none, 1 boatHelm chase bench, 2 boatFish deck bench
    char prompt[48];             // current interaction prompt (logged; the shell may draw it)
    float boatHeading = 0.0f, boatSpeed = 0.0f, boatThrottle = 0.0f, boatSteer = 0.0f;
    osg::Vec3 boatPos;           // boat position in the local render frame
    osg::Vec3 deckPos, deckVel;  // feet in the boat's reference frame (+z forward, +x starboard)
    float deckYaw = 0.0f;        // heading in the boat frame; 0 looks along the bow
    bool deckGrounded = true;
    float helmYaw = 0.0f, helmPitch = -0.05f;
    float orbitYaw = 0.0f, orbitPitch = 0.22f, orbitDist = 13.0f;
    osg::Vec3 camPos;
    bool camInit = false;
    float ashoreT = 0.0f;
    bool ashoreValid = false;
    float ashoreGrace = 0.0f;   // Wave 14 (ux5): hold a cached step-ashore spot across probe misses
    osg::Vec3 ashoreOut;         // local render position of the cached step-ashore spot
    float ashoreG = 0.0f;
    osg::Vec3 ashoreEp;          // boat-frame exit point that found it

    // free camera (FlyCamera.js)
    bool freeCam = false;
    osg::Vec3 flyPos;
    osg::Vec3 flyVel;
    float flyYaw = 0.0f, flyPitch = 0.0f;

    // remembered walker pose while the free camera is active
    osg::Vec3 savedPos;
    float savedYaw = 0.0f, savedPitch = 0.0f;
    int savedMode = 0;
};
static State g_s;
static bool g_active = false;
static bool g_log = false;
static FILE* g_logFile = 0;

static inline osg::Vec3 forwardFrom(float yaw, float pitch)
{
    // Reference frame -> local frame (see twWorldX): ref fwd = (-sin y cos p, sin p, -cos y cos p)
    // maps to local (sin y cos p, -cos y cos p, sin p). yaw = PI, pitch = -0.05 gives the title
    // camera's (0, +1, -0.05).
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    return osg::Vec3(std::sin(yaw) * cp, -std::cos(yaw) * cp, sp);
}
static inline osg::Vec3 rightFrom(float yaw, float pitch)
{
    osg::Vec3 r = forwardFrom(yaw, pitch) ^ osg::Vec3(0.0f, 0.0f, 1.0f);
    r.normalize();
    return r;
}

// Walkable surface: height field plus the boardwalk and the pier deck. The pier is a ledge, so it
// only counts when it is a step (0.45 m) above the feet at most -- swimming under it must not snap
// the player onto it.
static float groundAt(float x, float y, float maxZ)
{
    float g = islandHeight(x, y);
    const float bw = twBoardwalk::walkDeckAt(x, y);
    if (bw > g) g = bw;
    const float pd = twPier::walkDeckAt(x, y);
    if (pd > g && pd <= maxZ + 0.45f) g = pd;
    // N8: walkable collider boxes (village porches and their front steps). TW_COLLIDERS=0 leaves
    // the old surface untouched, which is the A/B and regression fallback.
    if (twColliders::ready())
    {
        const float cw = twColliders::groundHeightAt(x, y, maxZ);
        if (cw > g) g = cw;
    }
    return g;
}

static inline void setPrompt(const char* text)
{
    std::snprintf(g_s.prompt, sizeof(g_s.prompt), "%s", text ? text : "");
}

// Footstep surface (Player.js:286-297; surfaces: 0 sand, 1 wetsand, 2 grass, 3 wood, 4 rock,
// 5 water). Wood = boardwalk / pier / collider decks above the sand; rock = steep ground (the port
// maps the reference's grass at h > 3.6 to grass, and steep slopes on the way up to rock).
static int surfaceType(float depth)
{
    const State& s = g_s;
    if (depth > 0.12f) return 5;
    if (depth > 0.02f) return 1;
    const float x = s.position.x(), y = s.position.y();
    const float th = islandHeight(x, y);
    float deck = twBoardwalk::walkDeckAt(x, y);
    const float pd = twPier::walkDeckAt(x, y);
    if (pd > deck) deck = pd;
    if (twColliders::ready())
    {
        const float cw = twColliders::groundHeightAt(x, y, s.position.z() + 0.1f);
        if (cw > deck) deck = cw;
    }
    if (deck > th + 0.05f && s.position.z() <= deck + 0.12f) return 3;
    if (th > 3.6f)
    {
        const float e = 0.5f;
        const float gx = (islandHeight(x + e, y) - islandHeight(x - e, y)) / (2.0f * e);
        const float gy = (islandHeight(x, y + e) - islandHeight(x, y - e)) / (2.0f * e);
        return (gx * gx + gy * gy > 0.72f) ? 4 : 2;
    }
    if (th < 0.6f) return 1;
    return 0;
}

static bool stepLogOn()
{
    static int cached = -1;
    if (cached < 0)
    {
        const char* e = std::getenv("TW_STEPLOG");
        cached = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return cached != 0;
}

static void playStep()
{
    const State& s = g_s;
    const int surface = s.surface;
#ifdef TW_AUDIO_EVENTS_API
    tw_audio::footstep(surface);
#endif
    if (stepLogOn())
        OSG_NOTICE << "[Tidewater] player: footstep surface=" << surface << " at "
                   << s.position << " mode=" << s.mode << std::endl;
}

static void init(float x, float y, float standZ, float yaw, float pitch)
{
    State& s = g_s;
    s.position.set(x, y, standZ);
    s.velocity.set(0.0f, 0.0f, 0.0f);
    s.yaw = yaw;
    s.pitch = pitch;
    s.mode = 0;
    s.surface = 0;
    s.grounded = true;
    s.bob = s.stepDist = 0.0f;
    s.camOff = s.camOffV = 0.0f;
    s.camYValid = false;
    s.waterH = s.waterMean = 0.0f;
    s.waterMeanValid = false;
    s.floating = true;
    s.crouch = false;
    s.crouchAmt = 0.0f;
    s.freeCam = false;
    s.flyPos = s.position + osg::Vec3(0.0f, 0.0f, EYE);
    s.flyVel.set(0.0f, 0.0f, 0.0f);
    s.flyYaw = yaw;
    s.flyPitch = pitch;
    s.savedPos = s.position;
    s.savedYaw = yaw;
    s.savedPitch = pitch;
    s.savedMode = 0;
    s.camMode = 0;
    s.bench = 0;
    s.prompt[0] = 0;
    s.boatHeading = s.boatSpeed = s.boatThrottle = s.boatSteer = 0.0f;
    s.boatPos.set(0.0f, 0.0f, 0.0f);
    s.deckPos.set(0.0f, 0.0f, 0.0f);
    s.deckVel.set(0.0f, 0.0f, 0.0f);
    s.deckYaw = 0.0f;
    s.deckGrounded = true;
    s.helmYaw = 0.0f; s.helmPitch = -0.05f;
    s.orbitYaw = 0.0f; s.orbitPitch = 0.22f; s.orbitDist = 13.0f;
    s.camInit = false;
    s.ashoreT = 0.0f; s.ashoreValid = false; s.ashoreG = 0.0f; s.ashoreGrace = 0.0f;
    s.ashoreOut.set(0.0f, 0.0f, 0.0f);
    s.ashoreEp.set(0.0f, 0.0f, 0.0f);
    g_active = true;
}

static void openLog(const char* path)
{
    if (!path || !path[0]) return;
    g_logFile = std::fopen(path, "w");
    if (!g_logFile) return;
    g_log = true;
    // N8: the trailing columns are additive (the old first 14 columns keep their meaning):
    // cam (0 chase / 1 helm), prompt, boat local position, boat heading/speed, throttle, steer.
    std::fprintf(g_logFile, "frame,time,feetX,feetY,feetZ,eyeX,eyeY,eyeZ,yaw,pitch,mode,grounded,"
                            "speed,water,cam,prompt,boatX,boatY,boatZ,boatHeading,boatSpeed,"
                            "throttle,steer\n");
}

static void logFrame(int frame, float simTime, const osg::Vec3& eye)
{
    if (!g_log || !g_logFile) return;
    const State& s = g_s;
    const float speed = std::sqrt(s.velocity.x() * s.velocity.x()
                                + s.velocity.y() * s.velocity.y()
                                + s.velocity.z() * s.velocity.z());
    std::fprintf(g_logFile, "%d,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%d,%d,%.4f,%.4f,"
                            "%d,%s,%.4f,%.4f,%.4f,%.5f,%.4f,%.4f,%.4f\n",
                 frame, simTime, s.position.x(), s.position.y(), s.position.z(),
                 eye.x(), eye.y(), eye.z(), s.yaw, s.pitch, s.mode, s.grounded ? 1 : 0,
                 speed, s.waterH, s.camMode, s.prompt[0] ? s.prompt : "-",
                 s.boatPos.x(), s.boatPos.y(), s.boatPos.z(), s.boatHeading, s.boatSpeed,
                 s.boatThrottle, s.boatSteer);
    std::fflush(g_logFile);
}

// F / free camera: FlyCamera.js starts at the current view, with zero velocity.
static void toggleFreeCam()
{
    if (!g_active) return;
    State& s = g_s;
    if (!s.freeCam)
    {
        s.freeCam = true;
        s.flyPos = s.position + osg::Vec3(0.0f, 0.0f, EYE);
        s.flyVel.set(0.0f, 0.0f, 0.0f);
        s.flyYaw = s.yaw;
        s.flyPitch = s.pitch;
        s.savedPos = s.position;
        s.savedYaw = s.yaw;
        s.savedPitch = s.pitch;
        s.savedMode = s.mode;
    }
    else
    {
        s.freeCam = false;
        s.position = s.savedPos;
        s.yaw = s.savedYaw;
        s.pitch = s.savedPitch;
        s.mode = s.savedMode;
        s.velocity.set(0.0f, 0.0f, 0.0f);
        s.camYValid = false;
    }
    OSG_NOTICE << "[Tidewater] player: free camera " << (s.freeCam ? "on" : "off") << std::endl;
}

// Critically damped eye-height offset (Player.js:194-197), copied so walking into deep water eases
// the view down instead of snapping it.
static float easeEye(float eyeY, float dt, bool modeChanged)
{
    State& s = g_s;
    if (!s.camYValid) { s.camOff = 0.0f; s.camOffV = 0.0f; s.camYValid = true; }
    else if (modeChanged) { s.camOff = s.camY - eyeY; }
    const float w = eyeSpring();
    const float e = std::exp(-w * dt);
    const float j = (s.camOffV + w * s.camOff) * dt;
    s.camOff = (s.camOff + j) * e;
    s.camOffV = (s.camOffV - w * j) * e;
    return eyeY + s.camOff;
}

static void setFreeCamPose(float dt)
{
    State& s = g_s;
    float dx = 0.0f, dy = 0.0f;
    g_in.consumeLook(dx, dy);
    s.flyYaw -= lookDx(dx) * lookSens();
    s.flyPitch += lookDy(dy) * lookSens();
    if (s.flyPitch > FLY_PITCH_LIMIT) s.flyPitch = FLY_PITCH_LIMIT;
    if (s.flyPitch < -FLY_PITCH_LIMIT) s.flyPitch = -FLY_PITCH_LIMIT;

    const float fast = g_in.downShift();
    const float speed = FLY_SPEED * (fast ? FLY_RUN_MULT : 1.0f);
    const osg::Vec3 fwd = forwardFrom(s.flyYaw, s.flyPitch);
    const osg::Vec3 right = rightFrom(s.flyYaw, s.flyPitch);
    osg::Vec3 move(0.0f, 0.0f, 0.0f);
    if (g_in.down(K_W)) move += fwd;
    if (g_in.down(K_S)) move -= fwd;
    if (g_in.down(K_D)) move += right;
    if (g_in.down(K_A)) move -= right;
    if (g_in.down(K_E) || g_in.down(K_SPACE)) move.z() += 1.0f;
    if (g_in.down(K_Q) || g_in.down(K_C) || g_in.downCtrl()) move.z() -= 1.0f;
    if (move.length2() > 0.0f) { move.normalize(); move *= speed; }
    const float k = 1.0f - std::exp(-dt * 8.0f);
    s.flyVel += (move - s.flyVel) * k;
    s.flyPos += s.flyVel * dt;
}

// Player.js updateWalk, with this build's ground function.
static void updateWalk(float dt)
{
    State& s = g_s;
    const osg::Vec3 fwd = forwardFrom(s.yaw, 0.0f);
    const osg::Vec3 right = rightFrom(s.yaw, 0.0f);
    osg::Vec3 wish(0.0f, 0.0f, 0.0f);
    if (g_in.down(K_W)) wish += fwd;
    if (g_in.down(K_S)) wish -= fwd;
    if (g_in.down(K_D)) wish += right;
    if (g_in.down(K_A)) wish -= right;
    if (wish.length2() > 0.0f) wish.normalize();

    const float depth = s.waterH - s.position.z();
    const float wade = std::max(0.0f, std::min(1.0f, depth / 1.2f));
    s.wade = wade;
    const bool sprint = g_in.downShift();
    const float speed = (sprint ? RUN_SPEED : WALK_SPEED)
                      * (1.0f + (WADE_SLOW - 1.0f) * wade);
    const float accel = s.grounded ? ACCEL_GROUND : ACCEL_AIR;
    const float k = 1.0f - std::exp(-accel * dt);
    s.velocity.x() += (wish.x() * speed - s.velocity.x()) * k;
    s.velocity.y() += (wish.y() * speed - s.velocity.y()) * k;

    if (s.grounded && g_in.hit(K_SPACE) && depth < 0.9f)
    {
        s.velocity.z() = JUMP_SPEED;
        s.grounded = false;
    }

    s.velocity.z() -= GRAVITY * dt;
    if (depth > 0.0f) s.velocity *= std::exp(-dt * depth * 0.8f);

    const osg::Vec3 old = s.position;
    s.position += s.velocity * dt;
    // N8: capsule vs solid colliders (Player.js:240) -- axis push-out, slidable along walls.
    if (twColliders::ready()) twColliders::resolveCapsule(s.position, RADIUS, HEIGHT, 0.4f);
    const float g = groundAt(s.position.x(), s.position.y(), s.position.z() + 0.45f);
    if (s.position.z() <= g)
    {
        s.position.z() = g;
        if (s.velocity.z() < 0.0f) s.velocity.z() = 0.0f;
        s.grounded = true;
    }
    else s.grounded = (s.position.z() - g) < 0.06f;

    const float moved = std::sqrt((s.position.x() - old.x()) * (s.position.x() - old.x())
                                + (s.position.y() - old.y()) * (s.position.y() - old.y()));
    if (s.grounded)
    {
        s.bob += moved * 2.4f;
        s.stepDist += moved;
        const float stride = sprint ? 0.9f : 0.62f;
        if (s.stepDist > stride)
        {
            s.stepDist = 0.0f;
            s.surface = surfaceType(depth);
            playStep();
        }
    }

    if (s.waterMean - s.position.z() > SWIM_DEPTH)
    {
        const bool wadedIn = s.grounded;
        s.mode = 1;
        if (wadedIn) s.position.z() = std::max(s.position.z(), s.waterH - SWIM_EYE + 0.1f);
        s.velocity.z() = wadedIn ? 0.0f : std::max(s.velocity.z() * 0.3f, -2.5f);
    }
}

// Player.js updateSwim.
static void updateSwim(float dt)
{
    State& s = g_s;
    const osg::Vec3 lookFwd = forwardFrom(s.yaw, s.pitch);
    const osg::Vec3 right = rightFrom(s.yaw, s.pitch);
    osg::Vec3 wish(0.0f, 0.0f, 0.0f);
    if (g_in.down(K_W)) wish += lookFwd;
    if (g_in.down(K_S)) wish -= lookFwd;
    if (g_in.down(K_D)) wish += right;
    if (g_in.down(K_A)) wish -= right;
    if (g_in.down(K_SPACE)) wish.z() += 1.0f;
    if (g_in.down(K_C) || g_in.downCtrl()) wish.z() -= 1.0f;
    if (wish.length2() > 0.0f) wish.normalize();

    const float surfaceY = s.waterH;
    const bool atSurface = s.floating && s.position.z() > surfaceY - 0.45f;
    if (atSurface && wish.z() > -0.25f && !g_in.down(K_C)) wish.z() = std::max(wish.z(), 0.0f);

    const bool sprint = g_in.downShift();
    const float speed = sprint ? SWIM_RUN_SPEED : SWIM_SPEED;
    const float k = 1.0f - std::exp(-dt * 3.0f);
    s.velocity += (wish * speed - s.velocity) * k;

    const float eyeTarget = surfaceY - SWIM_EYE + 0.1f;
    const bool diving = g_in.down(K_C) || (g_in.down(K_W) && s.pitch < -0.35f) || wish.z() < -0.1f;
    if (diving) s.floating = false;
    else if (s.position.z() > eyeTarget - 0.15f) s.floating = true;
    if (s.floating)
    {
        s.position.z() += (eyeTarget - s.position.z()) * (1.0f - std::exp(-dt * 5.0f));
        if (s.velocity.z() > 0.0f) s.velocity.z() *= 0.5f;
    }

    s.position += s.velocity * dt;
    s.position.z() = std::min(s.position.z(), surfaceY + 0.05f);
    // N8: swimmers also collide (Player.js:341: capsule radius 0.30, height 1.0, no step).
    if (twColliders::ready()) twColliders::resolveCapsule(s.position, RADIUS, 1.0f, 0.0f);
    const float g = groundAt(s.position.x(), s.position.y(), s.position.z() + 0.3f);
    if (s.position.z() < g + 0.25f) s.position.z() = g + 0.25f;

    s.stepDist += std::sqrt(s.velocity.x() * s.velocity.x() + s.velocity.y() * s.velocity.y()) * dt;
    if (s.stepDist > 1.3f) s.stepDist = 0.0f;

    if (s.waterMean - g < STAND_DEPTH)
    {
        s.mode = 0;
        s.position.z() = g;
        s.velocity.z() = 0.0f;
    }
}

// The frame update. Call after the clock is advanced and before anything reads the camera.
static void update(float dt, osg::Camera* cam, float waterLevel)
{
    if (!g_active || !cam) return;
    State& s = g_s;
    if (g_eLock > 0.0f) g_eLock -= dt;
    twBoatCtl::scriptTick();       // N8 scripted tests (no-op unless TW_BOARD_TEST / TW_DRIVE_TEST)
    twBoatCtl::syncBoatTelemetry();
    s.prompt[0] = 0;
    const int prevMode = s.mode;

    float dx = 0.0f, dy = 0.0f;
    g_in.consumeLook(dx, dy);

    if (s.freeCam)
    {
        // the free camera consumes look itself; put the values back for it
        g_in.lookX += dx; g_in.lookY += dy;
        setFreeCamPose(dt);
        const osg::Vec3 eye = s.flyPos;
        const osg::Vec3 fwd = forwardFrom(s.flyYaw, s.flyPitch);
        cam->setViewMatrixAsLookAt(osg::Vec3d(eye.x(), eye.y(), eye.z()),
                                   osg::Vec3d(eye.x() + fwd.x(), eye.y() + fwd.y(), eye.z() + fwd.z()),
                                   osg::Vec3d(0.0, 0.0, 1.0));
        return;
    }

    // N8: the reference updates the water query before the mode branch (Player.js:137-140), so
    // the swim threshold, the boat's step-ashore probe and the camera all read the same surface.
    s.waterH = g_waterQuery ? g_waterQuery(s.position.x(), s.position.y()) : waterLevel;
    if (!s.waterMeanValid) { s.waterMean = waterLevel; s.waterMeanValid = true; }
    else s.waterMean += (s.waterH - s.waterMean) * (1.0f - std::exp(-dt / 4.0f));

    // deck / boat: boat_controller.inc consumes the look and drives the camera itself.
    if (s.mode == 2 || s.mode == 3)
    {
        g_in.lookX += dx; g_in.lookY += dy;
        if (s.mode == 2) twBoatCtl::updateDeck(dt, cam);
        else             twBoatCtl::updateBoat(dt, cam);
        return;
    }

    s.yaw -= lookDx(dx) * lookSens();
    s.pitch += lookDy(dy) * lookSens();
    if (s.pitch > PITCH_LIMIT) s.pitch = PITCH_LIMIT;
    if (s.pitch < -PITCH_LIMIT) s.pitch = -PITCH_LIMIT;

    // E at the boat: board from the pier / beach / shallows (Player.js:161-171). In the boat's
    // boardPoint radius the prompt wins; E starts the deck state and returns (no walk this frame).
    if (twBoatCtl::nearBoat())
    {
        setPrompt("E Board boat");
        if (ePressed()) { twBoatCtl::boardBoat(); return; }
    }

    s.crouch = g_in.down(K_C) && s.mode == 0 && s.grounded;
    // Crouch is a local addition (the reference has no walk crouch; C is dive there). It reuses the
    // eye-height spring constant so it eases at the same rate as a wade-in.
    {
        const float target = s.crouch ? 1.0f : 0.0f;
        s.crouchAmt += (target - s.crouchAmt) * (1.0f - std::exp(-eyeSpring() * dt));
    }
    if (s.mode == 0) updateWalk(dt);
    else updateSwim(dt);

    osg::Vec3 eye = s.position;
    if (s.mode == 0)
    {
        const float eyeH = EYE * (1.0f - (1.0f - CROUCH_EYE_MULT) * s.crouchAmt);
        eye.z() += eyeH + std::sin(s.bob) * 0.035f * (1.0f - 0.6f * s.wade);
    }
    else eye.z() += SWIM_EYE;
    eye.z() = easeEye(eye.z(), dt, s.mode != prevMode);

    const osg::Vec3 fwd = forwardFrom(s.yaw, s.pitch);
    cam->setViewMatrixAsLookAt(osg::Vec3d(eye.x(), eye.y(), eye.z()),
                               osg::Vec3d(eye.x() + fwd.x(), eye.y() + fwd.y(), eye.z() + fwd.z()),
                               osg::Vec3d(0.0, 0.0, 1.0));
    s.camY = eye.z();
    s.camYValid = true;
}

static void shutdown()
{
    if (g_logFile) { std::fclose(g_logFile); g_logFile = 0; }
}

// P10 wildlife reads the walker as its "viewer" (the reference's Player: the birds and crabs react
// to the person, not to the camera; the authored TW_EYE shots have no viewer and stay quiet).
static void getViewer(float& x, float& y, float& z, float& speed, bool& onFoot)
{
    const State& s = g_s;
    x = s.position.x(); y = s.position.y(); z = s.position.z();
    speed = std::sqrt(s.velocity.x() * s.velocity.x() + s.velocity.y() * s.velocity.y());
    onFoot = g_active && !s.freeCam;
}

} // namespace twPlayer
#endif // TW_PLAYER_INC
