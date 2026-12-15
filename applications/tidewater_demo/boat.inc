// P15: the lobster boat and its wake.
//
// Geometry: the reference's own procedural boat, pulled out of the running page
// (round26/tools/setup_boat.js + exp26.py -> assets/boat/twboat.bin). The reference builds it in
// BoatModel.js out of HullBuilder / Wheelhouse / DeckGear / Running, merges per material and
// carries per-vertex linear albedo (`color`) plus aux = (rough, metal, pattern, anim). Everything
// baked here is the reference's data: 12 meshes, 45 025 vertices, 43 515 triangles, including the
// five animated parts (wheel, throttle, radar, propeller, rudder), each with the pivot/axis the
// reference rotates it about.
//
// Physics: BoatController.js ported statement by statement (rigid body, 32 buoyancy samples from
// HullLines.buildHullSamples, added mass, calm-water resistance, keel lift / cross-flow drag,
// propeller thrust, rudder in the propeller race, running trim, mooring lines, terrain grounding).
// One substitution: the reference reads hull water heights from a GPU query buffer 1-3 frames
// late; this build has the CPU mirror of the same query (twWaterQuery::sampleAt), so the samples
// are exact for the current frame.
//
// Wake: WakeSim.js's foam field (transom wash, propeller race, bow band, the V-shaped white water)
// ported to the CPU with the same hull-immersion map, the same washGen/bowGen formulas, the same
// noise and the same generation/decay/breakup. It lives in a 256 x 256 1 m-cell window that
// follows the boat and is drawn as a thin decal sheet conforming to the water surface. The
// reference's spectral height field (real Kelvin waves, aeration in the water column, the
// near-field template) is not reproduced; see REPORT26 闂?.
//
// Spray: BoatSpray.js ported (forebody contact segments, velocity/impact sources, per-kind
// emission, propeller-race droplets) onto the existing twSpray particle pool.

#ifndef TW_BOAT_INC
#define TW_BOAT_INC

#include "gen/tw_gen_boat.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>

#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/Depth>
#include <osg/BlendFunc>

namespace twBoat
{
    static const float RHO = 1025.0f;      // sea water density
    static const float GRAV = 9.81f;
    static const float PI_F = 3.14159265358979f;
    static const float DEG = PI_F / 180.0f;

    // The physics runs in the reference frame (+z forward, +y up, +x port at heading 0). The
    // scene is z-up: local = (-x_ref, z_ref, y_ref). M is its own inverse, det = -1.
    static inline osg::Vec3 toLocal(const osg::Vec3& r) { return osg::Vec3(-r.x(), r.z(), r.y()); }
    static inline osg::Vec3 toRef(const osg::Vec3& l) { return osg::Vec3(-l.x(), l.z(), l.y()); }
    // axial (rotation) vectors pick up det(M) = -1: a_local = -M a_ref = (ax, -az, -ay)
    static inline osg::Vec3 axialToLocal(const osg::Vec3& a) { return osg::Vec3(a.x(), -a.z(), -a.y()); }

    static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
    static inline float sat(float v) { return clampf(v, 0.0f, 1.0f); }
    // three's MathUtils.smoothstep(x, min, max)
    static inline float sstep(float x, float a, float b)
    {
        const float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    static inline float wrapPi(float a)
    {
        while (a > PI_F) a -= 2.0f * PI_F;
        while (a < -PI_F) a += 2.0f * PI_F;
        return a;
    }

    // ------------------------------------------------------------------ geometry (TWB1)
    struct MeshDef
    {
        char name[24];
        int nv, ni, animated;
        osg::Vec3 pivot, axis;         // local (scene) frame
        const float* verts;            // nv * 15 floats: pos3 nrm3 uv2 col3 aux4 (local frame)
        const unsigned int* idx;       // ni
        osg::ref_ptr<osg::MatrixTransform> mt;
        osg::ref_ptr<osg::Uniform> uM;
    };

    // ------------------------------------------------------------------ hull immersion map
    // WakeSim._bakeHull: design immersion below the waterline at (|x|, z) in the boat frame,
    // 24 x 112 cells over (0 .. 1.9 m, zAft - 0.8 .. wlEnd + 0.8), 7x7 Gaussian blur at 0.55 m.
    struct HullMap
    {
        int nx, nz;
        float x1, z0, z1;
        std::vector<float> d;
        float at(float ax, float z) const
        {
            if (nx < 2) return 0.0f;
            const float u = clampf(ax / x1, 0.0f, 1.0f) * (nx - 1);
            const float v = clampf((z - z0) / (z1 - z0), 0.0f, 1.0f) * (nz - 1);
            int i0 = (int)u, j0 = (int)v;
            if (i0 > nx - 2) i0 = nx - 2;
            if (j0 > nz - 2) j0 = nz - 2;
            const float fu = u - i0, fv = v - j0;
            const float a = d[j0 * nx + i0], b = d[j0 * nx + i0 + 1];
            const float c = d[(j0 + 1) * nx + i0], e = d[(j0 + 1) * nx + i0 + 1];
            return (a + (b - a) * fu) * (1.0f - fv) + (c + (e - c) * fu) * fv;
        }
    };

    struct Sample { osg::Vec3 p; float area, bottom; };
    struct Station { float z, area; };
    struct SprayContact
    {
        int side;
        osg::Vec3 a, b, n;
        float len;
        bool primed;
        float depth, rate, wet;
        osg::Vec3 vel, nrmW;
        float hw, rV, rI, demandV, demandI, nEmit;
        float carry[5];
    };

    struct Ctx
    {
        bool ready;
        std::vector<unsigned char> bin;
        std::vector<MeshDef> meshes;

        HullMap hull;
        std::vector<Sample> samples;
        std::vector<Station> stations;
        std::vector<SprayContact> contacts;
        float mass, comY, comZ;
        osg::Vec3 inertia;             // x pitch, y yaw, z roll (boat frame)
        float pitchStiffness;
        osg::Vec3 propeller, rudder;
        float rudderMaxAngle;
        float zAft, zBow, wlStart, wlEnd, deckY;

        // spray collision outline (BoatSpray.shape)
        float szAft, szShoulder, szStem, sHalfBeam, swlShoulder, swlStem, swlHalfBeam;
        float sySheerAft, sySheerStem, syBottom;
        osg::Vec3 sBoxMin, sBoxMax;

        // ---- state (reference frame)
        osg::Vec3 position;
        osg::Quat quaternion;
        osg::Vec3 velocity, angular;
        float throttle, throttleTarget, steer, rpm, thrust, speed, forwardSpeed;
        float wetFraction;
        bool driven, moored, hasWater;
        float acc;
        int stepCount;
        float age;
        osg::Vec3 moorAnchor;
        float moorHeading;
        std::vector<float> waterH, waterV, waterOff, hEff, qx, qz, gx, gz;
        float heading, roll, pitch;

        // ---- nodes
        osg::ref_ptr<osg::Group> group;
        osg::ref_ptr<osg::MatrixTransform> root;
        float wheelAngle, rudderAngle, throttleAngle, radarAngle, propAngle;

        // ---- wake
        std::vector<float> foam, foamN, turb, aer, gen, genTurb, genAer;
        std::vector<unsigned char> tex;
        int wN, wCell;
        int wOx, wOz;
        bool wInit, wakeSleep;
        // M2 N9: TW_WAKE=1 (default) feeds the wake field to ocean.frag (foam + aeration + Kelvin
        // wave slopes, sampled into the water normal / coverage / in-scatter); the old decal sheet
        // (boatwake.frag) is hidden and only rebuilt for TW_WAKE=0, which restores the old look
        // exactly (the sheet draws, the ocean ignores the field).
        bool wakeUseOcean;
        bool wakeSlopesDirty;          // the B/A channels still hold moving-boat slopes
        osg::ref_ptr<osg::Uniform> uWakeRect;   // (originX, originZ, 1/size, 0), on the ocean StateSet
        osg::ref_ptr<osg::Uniform> uBoatMat;    // twBoatMat: 1 = new material path, 0 = P15 fallback
        float foamGain, washW0, sourceGain, wakeTime, wakeMaxFoam, wakeIdle;
        osg::ref_ptr<osg::Image> wakeImg;
        osg::ref_ptr<osg::Texture2D> wakeTex;
        osg::ref_ptr<osg::Geometry> wakeGeo;
        osg::ref_ptr<osg::Vec3Array> wakeV;
        osg::ref_ptr<osg::Vec2Array> wakeUV;
        osg::ref_ptr<osg::Vec4Array> wakeC;
        osg::ref_ptr<osg::DrawArrays> wakeDraw;
        osg::ref_ptr<osg::Geode> wakeGeode;
        // M2 N9: per-mesh material kind for boat.frag (0 hull, 1 gelcoat, 2 wood, 3 fittings,
        // 4 trap, 5 glow, 6 glass); passed as a uniform because each bucket is its own mesh.
        std::vector<osg::ref_ptr<osg::Uniform> > uBoatKind;

        // ---- scripted route
        int pathMode;                  // 0 none, 1 preset, 2 waypoints
        std::vector<osg::Vec2> wps;
        int wpIndex;
        float pathTime;
        bool keysDrive;
        // N8: the first-person player at the helm (player.inc / boat_controller.inc) drives through
        // the same throttle/steer fields. When playerControl is set, applyInput takes its throttle
        // and rudder from playerThrottle/playerSteer instead of the TW_BOAT_DRIVE keys or a scripted
        // route, so TW_BOAT_DRIVE=1 keeps its old behaviour exactly while the player is not driving.
        bool playerControl;
        float playerThrottle, playerSteer;

        // ---- telemetry
        FILE* log;
        float logT;
        int sprayEmitted;
        float sprayAcc;
    };

    static Ctx g_b;
    static unsigned int g_rand = 0x9e3779b9u;
    static inline float brand()
    {
        g_rand ^= g_rand << 13; g_rand ^= g_rand >> 17; g_rand ^= g_rand << 5;
        return (float)(g_rand >> 8) * (1.0f / 16777216.0f);
    }

    // ------------------------------------------------------------------ WakeSim noise
    static inline float wakeHash(int ix, int iy)
    {
        unsigned int v = ((unsigned int)ix * 0x8da6b343u) ^ ((unsigned int)iy * 0xd8163841u);
        v = (v ^ (v >> 13)) * 0x5bd1e995u;
        v = v ^ (v >> 15);
        return (float)(v >> 8) * (1.0f / 16777216.0f);
    }
    static inline float wakeNoise(float qx, float qy)
    {
        const float fx = std::floor(qx), fy = std::floor(qy);
        const float rx = qx - fx, ry = qy - fy;
        const float ux = rx * rx * (3.0f - 2.0f * rx), uy = ry * ry * (3.0f - 2.0f * ry);
        const int ix = (int)fx, iy = (int)fy;
        const float a = wakeHash(ix, iy), b = wakeHash(ix + 1, iy);
        const float c = wakeHash(ix, iy + 1), e = wakeHash(ix + 1, iy + 1);
        const float ab = a + (b - a) * ux, cd = c + (e - c) * ux;
        return ab + (cd - ab) * uy;
    }
    static inline float pxOf(int ix, int ox, float cell) { return ((float)ox + (float)ix + 0.5f) * cell; }
    static inline float pzOf(int iz, int oz, float cell) { return ((float)oz + (float)iz + 0.5f) * cell; }

    // ------------------------------------------------------------------ pose helpers
    static osg::Vec3 worldOf(const osg::Vec3& pLocal)
    {
        return g_b.quaternion * pLocal + g_b.position;
    }
    static void toWorld(const osg::Vec3& pLocal, osg::Vec3& out)
    {
        out = g_b.quaternion * pLocal + g_b.position;
    }

    // ------------------------------------------------------------------ loading
    static bool loadGeometry(const std::string& dir)
    {
        FILE* fp = std::fopen((dir + "twboat.bin").c_str(), "rb");
        if (!fp)
        {
            OSG_WARN << "[Tidewater] boat geometry missing: " << dir << "twboat.bin" << std::endl;
            return false;
        }
        std::fseek(fp, 0, SEEK_END);
        const long size = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);
        g_b.bin.resize((size_t)size);
        const size_t got = std::fread(g_b.bin.data(), 1, g_b.bin.size(), fp);
        std::fclose(fp);
        if (got != g_b.bin.size() || size < 9 || std::memcmp(g_b.bin.data(), "TWB1", 4) != 0)
        {
            OSG_WARN << "[Tidewater] boat geometry is not a TWB1 file" << std::endl;
            return false;
        }
        const unsigned int n = *(const unsigned int*)(g_b.bin.data() + 4);
        const unsigned char* base = g_b.bin.data();
        size_t tri = 0, verts = 0;
        for (unsigned int i = 0; i < n; ++i)
        {
            const unsigned char* rec = base + 8 + (size_t)i * 72;
            MeshDef m;
            std::memcpy(m.name, rec, 24); m.name[23] = 0;
            std::memcpy(&m.nv, rec + 24, 4);
            std::memcpy(&m.ni, rec + 28, 4);
            float piv[3], ax[3];
            std::memcpy(piv, rec + 32, 12);
            std::memcpy(ax, rec + 44, 12);
            unsigned int anim = 0, voff = 0, ioff = 0;
            std::memcpy(&anim, rec + 56, 4);
            std::memcpy(&voff, rec + 60, 4);
            std::memcpy(&ioff, rec + 64, 4);
            m.pivot.set(piv[0], piv[1], piv[2]);
            m.axis.set(ax[0], ax[1], ax[2]);
            m.animated = (int)anim;
            m.verts = (const float*)(base + voff);
            m.idx = (const unsigned int*)(base + ioff);
            g_b.meshes.push_back(m);
            tri += (size_t)m.ni / 3;
            verts += (size_t)m.nv;
        }
        OSG_NOTICE << "[Tidewater] boat model: " << g_b.bin.size() << " B, " << g_b.meshes.size()
                   << " meshes, " << verts << " verts, " << tri << " triangles" << std::endl;
        return true;
    }

    static bool loadHullMap(const std::string& dir)
    {
        FILE* fp = std::fopen((dir + "twboat_hull.txt").c_str(), "r");
        if (!fp) return false;
        int nx = 0, nz = 0;
        float x1 = 0, z0 = 0, z1 = 0;
        if (std::fscanf(fp, "%d %d %f %f %f", &nx, &nz, &x1, &z0, &z1) != 5) { std::fclose(fp); return false; }
        g_b.hull.nx = nx; g_b.hull.nz = nz;
        g_b.hull.x1 = x1; g_b.hull.z0 = z0; g_b.hull.z1 = z1;
        g_b.hull.d.resize((size_t)nx * (size_t)nz);
        for (size_t i = 0; i < g_b.hull.d.size(); ++i)
            if (std::fscanf(fp, "%f", &g_b.hull.d[i]) != 1) g_b.hull.d[i] = 0.0f;
        std::fclose(fp);
        return true;
    }

    static void loadSamples(const std::string& dir)
    {
        FILE* fp = std::fopen((dir + "twboat_samples.txt").c_str(), "r");
        if (!fp) return;
        Sample s;
        while (std::fscanf(fp, "%f %f %f %f %f", &s.p[0], &s.p[1], &s.p[2], &s.area, &s.bottom) == 5)
            g_b.samples.push_back(s);
        std::fclose(fp);
    }

    static void loadHydro(const std::string& dir)
    {
        g_b.mass = 3204.0f;
        g_b.comY = 0.3f; g_b.comZ = -0.7377f;
        g_b.inertia.set(14563.5f, 15705.4f, 4330.27f);
        g_b.rudderMaxAngle = 0.61f;
        g_b.propeller.set(0.0f, -0.53f, -3.3f);
        g_b.rudder.set(0.0f, -0.52f, -3.58f);
        g_b.zAft = -3.9f; g_b.zBow = 4.3f; g_b.wlStart = -3.9f; g_b.wlEnd = 3.893f;
        g_b.deckY = 0.35f;
        FILE* fp = std::fopen((dir + "twboat_hydro.txt").c_str(), "r");
        if (!fp) return;
        char key[32];
        float a, b, c;
        while (std::fscanf(fp, "%31s", key) == 1)
        {
            if (!std::strcmp(key, "mass")) { std::fscanf(fp, "%f", &a); g_b.mass = a; }
            else if (!std::strcmp(key, "com")) { std::fscanf(fp, "%f %f %f", &a, &b, &c); g_b.comY = b; g_b.comZ = c; }
            else if (!std::strcmp(key, "inertia")) { std::fscanf(fp, "%f %f %f", &a, &b, &c); g_b.inertia.set(a, b, c); }
            else if (!std::strcmp(key, "pitchStiffness")) { std::fscanf(fp, "%f", &a); g_b.pitchStiffness = a; }
            else if (!std::strcmp(key, "station"))
            {
                int i = 0; std::fscanf(fp, "%d %f %f", &i, &a, &b);
                Station st = { a, b }; g_b.stations.push_back(st);
            }
            else { char line[256]; if (!std::fgets(line, sizeof(line), fp)) break; }
        }
        std::fclose(fp);
    }

    static void loadSpray(const std::string& dir)
    {
        g_b.szAft = -3.9f; g_b.szShoulder = 1.0f; g_b.szStem = 4.3f;
        g_b.sHalfBeam = 1.47f; g_b.swlShoulder = 1.0f; g_b.swlStem = 3.893f; g_b.swlHalfBeam = 1.22f;
        g_b.sySheerAft = 1.03f; g_b.sySheerStem = 1.64f; g_b.syBottom = -0.8f;
        g_b.sBoxMin.set(-1.25f, 0.98f, -0.35f);
        g_b.sBoxMax.set(1.25f, 2.41f, 1.45f);
        FILE* fp = std::fopen((dir + "twboat_spray.txt").c_str(), "r");
        if (!fp) return;
        char line[512];
        while (std::fgets(line, sizeof(line), fp))
        {
            if (line[0] == 'C')
            {
                SprayContact c;
                std::memset(&c, 0, sizeof(c));
                float ax, ay, az, bx, by, bz, nx, ny, nz;
                int side = 1; float len = 0;
                if (std::sscanf(line + 1, "%d %f %f %f %f %f %f %f %f %f %f",
                                &side, &ax, &ay, &az, &bx, &by, &bz, &nx, &ny, &nz, &len) == 11)
                {
                    c.side = side; c.a.set(ax, ay, az); c.b.set(bx, by, bz);
                    c.n.set(nx, ny, nz); c.len = len;
                    g_b.contacts.push_back(c);
                }
            }
            else if (line[0] == 'S')
            {
                char k[32]; float v = 0;
                if (std::sscanf(line + 1, "%31s %f", k, &v) == 2)
                {
                    if (!std::strcmp(k, "zAft")) g_b.szAft = v;
                    else if (!std::strcmp(k, "zShoulder")) g_b.szShoulder = v;
                    else if (!std::strcmp(k, "zStem")) g_b.szStem = v;
                    else if (!std::strcmp(k, "halfBeam")) g_b.sHalfBeam = v;
                    else if (!std::strcmp(k, "wlShoulder")) g_b.swlShoulder = v;
                    else if (!std::strcmp(k, "wlStem")) g_b.swlStem = v;
                    else if (!std::strcmp(k, "wlHalfBeam")) g_b.swlHalfBeam = v;
                    else if (!std::strcmp(k, "ySheerAft")) g_b.sySheerAft = v;
                    else if (!std::strcmp(k, "ySheerStem")) g_b.sySheerStem = v;
                    else if (!std::strcmp(k, "yBottom")) g_b.syBottom = v;
                }
            }
            else if (line[0] == 'B')
            {
                float a[3], b[3];
                if (std::sscanf(line + 1, "%f %f %f %f %f %f", &a[0], &a[1], &a[2], &b[0], &b[1], &b[2]) == 6)
                {
                    g_b.sBoxMin.set(a[0], a[1], a[2]);
                    g_b.sBoxMax.set(b[0], b[1], b[2]);
                }
            }
        }
        std::fclose(fp);
    }

    // ------------------------------------------------------------------ water / physics
    static void updateWaterHeights(float dt)
    {
        const int n = (int)g_b.samples.size();
        for (int i = 0; i < n; ++i)
        {
            const Sample& s = g_b.samples[i];
            const osg::Vec3 w = worldOf(s.p);
            // twWaterQuery works in the scene's z-up frame: (x, y) = the ground plane
            const float lx = -w.x(), ly = w.z();
            const twWaterQuery::QSample q = twWaterQuery::sampleAt(lx, ly);
            const float h = q.height;                  // local up == reference y
            float wv = 0.0f;
            if (g_b.hasWater && dt > 1e-4f)
            {
                const float dx = lx - g_b.qx[i], dz = ly - g_b.qz[i];
                wv = (h - g_b.waterH[i] - 0.5f * ((q.nx + g_b.gx[i]) * dx + (q.nz + g_b.gz[i]) * dz)) / dt;
            }
            if (g_b.hasWater) g_b.waterOff[i] = g_b.hEff[i] - h;
            else g_b.waterOff[i] = 0.0f;
            g_b.waterV[i] += (clampf(wv, -3.0f, 3.0f) - g_b.waterV[i]) * 0.5f;
            g_b.waterH[i] = h;
            g_b.hEff[i] = h + g_b.waterOff[i];
            g_b.qx[i] = lx; g_b.qz[i] = ly;
            g_b.gx[i] = q.nx; g_b.gz[i] = q.nz;
        }
        g_b.hasWater = true;
        g_b.age = 0.0f;
    }

    static float sampleWaterAt(const osg::Vec3& p)
    {
        int best = -1;
        float bd = 1e30f;
        for (int i = 0; i < (int)g_b.samples.size(); ++i)
        {
            const osg::Vec3 w = worldOf(g_b.samples[i].p);
            const float d = (w.x() - p.x()) * (w.x() - p.x()) + (w.z() - p.z()) * (w.z() - p.z());
            if (d < bd) { bd = d; best = i; }
        }
        return (best >= 0 && g_b.hasWater) ? g_b.hEff[best] : 0.0f;
    }

    static void stepPhysics(float h);

    static void groundContacts(const osg::Vec3& comW, osg::Vec3& F, osg::Vec3& T)
    {
        static const osg::Vec3 pts[8] = {
            osg::Vec3(0, -0.7f, 3.2f), osg::Vec3(0, -0.75f, 0), osg::Vec3(0, -0.72f, -3.4f),
            osg::Vec3(1.1f, -0.4f, 1.5f), osg::Vec3(-1.1f, -0.4f, 1.5f),
            osg::Vec3(1.2f, -0.35f, -2.5f), osg::Vec3(-1.2f, -0.35f, -2.5f),
            osg::Vec3(0, 0.2f, 4.2f)
        };
        for (int k = 0; k < 8; ++k)
        {
            osg::Vec3 pw; toWorld(pts[k], pw);
            const float ground = twTerrain::height(-pw.x(), pw.z());   // reference y
            const float pen = ground - pw.y();
            if (pen <= 0.0f) continue;
            const osg::Vec3 r = pw - comW;
            const osg::Vec3 vp = (g_b.angular ^ r) + g_b.velocity;
            const float fn = pen * 400000.0f - std::min(vp.y(), 0.0f) * 30000.0f;
            const osg::Vec3 f(-vp.x() * 6000.0f, std::max(fn, 0.0f), -vp.z() * 6000.0f);
            F += f;
            T += r ^ f;
        }
    }

    static void stepPhysics(float h)
    {
        const float m = g_b.mass;
        osg::Vec3 F(0.0f, -m * GRAV, 0.0f);
        osg::Vec3 T(0.0f, 0.0f, 0.0f);
        const osg::Vec3 comLocal(0.0f, g_b.comY, g_b.comZ);
        const osg::Vec3 comW = worldOf(comLocal);
        const osg::Quat invQ = g_b.quaternion.conj();

        g_b.age = std::min(g_b.age + h, 0.12f);
        const float blend = std::exp(-h / 0.06f);

        const int n = (int)g_b.samples.size();
        float wetArea = 0.0f, totalArea = 0.0f, immersion = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            g_b.waterOff[i] *= blend;
            const float hw = g_b.waterH[i] + g_b.waterV[i] * g_b.age + g_b.waterOff[i];
            g_b.hEff[i] = hw;
            const osg::Vec3 pw = worldOf(g_b.samples[i].p);
            const float depth = hw - pw.y();
            totalArea += g_b.samples[i].area;
            if (depth <= 0.0f) continue;
            const float sub = std::min(depth, 1.6f);
            const float wet = std::min(1.0f, depth / 0.3f);
            wetArea += g_b.samples[i].area * wet;
            immersion += g_b.samples[i].area * std::min(sub / std::max(-g_b.samples[i].p.y(), 0.05f), 1.5f);
            const osg::Vec3 r = pw - comW;
            const osg::Vec3 vp = (g_b.angular ^ r) + g_b.velocity;
            const float vy = vp.y() - g_b.waterV[i] * 0.6f;
            const float wetK = std::min(1.0f, sub / 0.25f) * g_b.samples[i].area;
            const float fy = RHO * GRAV * g_b.samples[i].area * sub
                           - (1800.0f * vy + 900.0f * vy * std::fabs(vy)) * wetK;
            const osg::Vec3 f(0.0f, fy, 0.0f);
            F += f; T += r ^ f;
        }
        const float wet = totalArea > 0.0f ? wetArea / totalArea : 0.0f;
        g_b.wetFraction = wet;
        const float imm = totalArea > 0.0f ? clampf(immersion / totalArea, 0.0f, 1.0f) : 0.0f;
        const float wetD = std::min(1.0f, wet * 1.6f);
        const osg::Vec3 fwd = g_b.quaternion * osg::Vec3(0, 0, 1);
        const osg::Vec3 side = g_b.quaternion * osg::Vec3(1, 0, 0);
        const osg::Vec3 up = g_b.quaternion * osg::Vec3(0, 1, 0);
        const osg::Vec3 vl = invQ * g_b.velocity;
        const float u = vl.z(), vs = vl.x();
        g_b.speed = g_b.velocity.length();
        g_b.forwardSpeed = u;
        const osg::Vec3 aLoc = invQ * g_b.angular;

        // ---- calm-water resistance (friction + wave-making hump + planing)
        const float au = std::fabs(u);
        const float R = (40.0f * au + 22.0f * au * au + 3000.0f * sstep(au, 2.8f, 5.4f)
                       + 55.0f * au * au * sstep(au, 7.0f, 11.0f)) * wetD;
        {
            const osg::Vec3 pw = worldOf(osg::Vec3(0.0f, -0.2f, g_b.comZ));
            const osg::Vec3 f = fwd * (-R * (u < 0.0f ? -1.0f : 1.0f));
            F += f; T += (pw - comW) ^ f;
        }
        F += g_b.velocity * (-3.3f * g_b.speed);

        // ---- lateral hydrodynamics along the keel
        for (size_t k = 0; k < g_b.stations.size(); ++k)
        {
            const float sz = g_b.stations[k].z, A = g_b.stations[k].area;
            const float lateralY = 0.06f;
            const float vk = vs + aLoc.y() * (sz - g_b.comZ) - aLoc.z() * (lateralY - g_b.comY);
            const float Y = -0.5f * RHO * A * (0.5f * au * vk + 1.1f * vk * std::fabs(vk)) * wetD;
            const osg::Vec3 pw = worldOf(osg::Vec3(0.0f, lateralY, sz));
            const osg::Vec3 f = side * Y;
            F += f; T += (pw - comW) ^ f;
        }

        // ---- propeller: thrust falls off towards the pitch speed, prop walk astern
        const osg::Vec3 propW = worldOf(g_b.propeller);
        const float propSub = sampleWaterAt(propW) - propW.y();
        const float propWet = clampf(propSub / 0.3f + 0.5f, 0.0f, 1.0f);
        const int dir = g_b.driven ? (g_b.throttle > 0.0f ? 1 : (g_b.throttle < 0.0f ? -1 : 0)) : 0;
        const float nrm = g_b.rpm * ((g_b.driven && std::fabs(g_b.throttle) > 0.02f) ? 1.0f : 0.0f);
        const float maxThrust = 26000.0f, pitchSpeed = 16.0f, reverseFactor = 0.45f;
        float thrust = 0.0f;
        if (dir > 0)
            thrust = maxThrust * nrm * nrm * std::max(0.0f, 1.0f - std::max(u, 0.0f) / (pitchSpeed * std::max(nrm, 0.2f)));
        else if (dir < 0)
            thrust = -reverseFactor * maxThrust * nrm * nrm * std::max(0.0f, 1.0f - std::max(-u, 0.0f) / (pitchSpeed * 0.6f * std::max(nrm, 0.2f)));
        thrust *= propWet;
        g_b.thrust = thrust;
        {
            osg::Vec3 f = fwd * thrust;
            F += f; T += (propW - comW) ^ f;
            if (thrust < 0.0f) { f = side * (-thrust * 0.08f); F += f; T += (propW - comW) ^ f; }
        }

        // ---- rudder: lifting surface in the propeller race
        const osg::Vec3 rudW = worldOf(osg::Vec3(0.0f, -0.15f, g_b.rudder.z()));
        const float race = std::max(thrust, 0.0f) * 2.0f / (RHO * 0.14f);
        const float Ur2 = u * std::fabs(u) + 0.9f * race;
        const float Ur = std::sqrt(std::fabs(Ur2)) * (Ur2 < 0.0f ? -1.0f : 1.0f);
        const float vRud = vs + aLoc.y() * (g_b.rudder.z() - g_b.comZ);
        const float delta = g_b.steer * 0.6f + (std::fabs(Ur) > 0.3f
                            ? std::atan2(vRud, std::fabs(Ur)) * (Ur < 0.0f ? -1.0f : 1.0f) : 0.0f);
        const float d = clampf(delta, -0.7f, 0.7f);
        const float lift = 0.5f * RHO * 0.12f * std::fabs(Ur2) * 2.8f * std::sin(d) * std::cos(d)
                         * propWet * (Ur2 < 0.0f ? -1.0f : 1.0f);
        {
            osg::Vec3 f = side * (-lift);
            F += f; T += (rudW - comW) ^ f;
            f = fwd * (-std::fabs(lift * std::sin(d)) * 0.8f * (u < 0.0f ? -1.0f : 1.0f));
            F += f; T += (rudW - comW) ^ f;
        }

        // ---- running trim and rise: the bow lifts over the hump, then the hull runs a few deg
        const float trim = (2.8f * sstep(u, 2.5f, 4.8f) - 0.8f * sstep(u, 4.8f, 7.5f)
                          - 0.4f * sstep(u, 7.5f, 10.5f)) * DEG;
        T += side * (g_b.pitchStiffness * trim * imm * -1.0f);
        F += up * (m * GRAV * 0.15f * sstep(u, 3.5f, 9.0f) * imm);

        // ---- extra angular damping (appendages, bilge), scaled by wetness
        const float wd = 0.2f + wetD;
        T += g_b.quaternion * (osg::Vec3(-aLoc.x() * 25000.0f, -aLoc.y() * 2000.0f,
              -aLoc.z() * (4500.0f + 900.0f * au)) * wd);

        // ---- mooring lines when docked and not driven
        if (g_b.moored && !g_b.driven)
        {
            const float k = 5500.0f, c = 4200.0f;
            F.x() += (g_b.moorAnchor.x() - g_b.position.x()) * k - g_b.velocity.x() * c;
            F.z() += (g_b.moorAnchor.z() - g_b.position.z()) * k - g_b.velocity.z() * c;
            const osg::Vec3 fw = g_b.quaternion * osg::Vec3(0, 0, 1);
            float dy = g_b.moorHeading - std::atan2(fw.x(), fw.z());
            dy = std::atan2(std::sin(dy), std::cos(dy));
            T.y() += dy * 60000.0f - g_b.angular.y() * 30000.0f;
        }

        groundContacts(comW, F, T);

        // ---- pier piles / solid colliders near the waterline (N8; BoatController.js:504-525).
        // The reference resolves a capsule at the hull outline against the collider world and pushes
        // the hull away. Only the pier piles, bollards and near-shore solid boxes overlap the
        // capsule's height band, so the boat can run aground on the pier instead of driving through
        // it. TW_COLLIDERS=0 turns the whole collider world off (and this with it).
        if (twColliders::ready())
        {
            static const osg::Vec3 outline[7] = {
                osg::Vec3(0, 0.3f, 4.1f), osg::Vec3(1.2f, 0.3f, 2.0f), osg::Vec3(-1.2f, 0.3f, 2.0f),
                osg::Vec3(1.4f, 0.3f, -1.0f), osg::Vec3(-1.4f, 0.3f, -1.0f),
                osg::Vec3(1.2f, 0.3f, -3.8f), osg::Vec3(-1.2f, 0.3f, -3.8f)
            };
            for (int k = 0; k < 7; ++k)
            {
                osg::Vec3 pw; toWorld(outline[k], pw);
                osg::Vec3 tmp = toLocal(pw);
                tmp.z() -= 0.9f;
                if (!twColliders::resolveCapsule(tmp, 0.25f, 1.6f, 0.0f)) continue;
                const osg::Vec3 pwl = toLocal(pw);
                const float dlx = tmp.x() - pwl.x(), dly = tmp.y() - pwl.y();
                // local x = -ref x, local y = ref z  ->  ref dx = -dlx, ref dz = dly
                const osg::Vec3 r = pw - comW;
                const osg::Vec3 vp = (g_b.angular ^ r) + g_b.velocity;
                const osg::Vec3 f(-dlx * 260000.0f - vp.x() * 8000.0f, 0.0f,
                                  dly * 260000.0f - vp.z() * 8000.0f);
                F += f;
                T += r ^ f;
            }
        }

        // ---- integrate (semi-implicit Euler with added mass in the boat frame)
        const float am[3] = { 0.6f, 0.7f, 0.05f };   // sway, heave, surge
        const float ai[3] = { 1.0f, 0.4f, 0.2f };    // pitch, yaw, roll
        osg::Vec3 fl = invQ * F;
        fl.x() /= m * (1.0f + am[0] * wetD);
        fl.y() /= m * (1.0f + am[1] * wetD);
        fl.z() /= m * (1.0f + am[2] * wetD);
        g_b.velocity += (g_b.quaternion * fl) * h;
        osg::Vec3 tl = invQ * T;
        tl.x() /= g_b.inertia.x() * (1.0f + ai[0] * wetD);
        tl.y() /= g_b.inertia.y() * (1.0f + ai[1] * wetD);
        tl.z() /= g_b.inertia.z() * (1.0f + ai[2] * wetD);
        g_b.angular += (g_b.quaternion * tl) * h;

        osg::Vec3 comNow = comW + g_b.velocity * h;
        const osg::Vec3 w = g_b.angular;
        const float angle = w.length() * h;
        if (angle > 1e-8f)
        {
            const osg::Vec3 axis = w / w.length();
            osg::Quat dq(angle, axis);
            g_b.quaternion = dq * g_b.quaternion;
            g_b.quaternion /= g_b.quaternion.length();
        }
        g_b.position = comNow - (g_b.quaternion * comLocal);

        if (!(std::isfinite(g_b.position.x()) && std::isfinite(g_b.position.y())
              && std::isfinite(g_b.position.z()) && std::isfinite(g_b.quaternion.w())))
        {
            g_b.position = g_b.moorAnchor;
            g_b.position.y() = 0.0f;
            g_b.quaternion = osg::Quat(g_b.moorHeading, osg::Vec3(0, 1, 0));
            g_b.velocity.set(0, 0, 0); g_b.angular.set(0, 0, 0);
            g_b.throttle = g_b.steer = g_b.rpm = 0.0f;
            OSG_WARN << "[Tidewater] boat integration reset" << std::endl;
        }
    }

    static void step(float dt)
    {
        if (!g_b.ready || dt <= 0.0f) return;
        // engine spools after the lever (~0.9 s up, 1.3 s down)
        const float lever = g_b.driven ? std::fabs(g_b.throttle) : 0.0f;
        const float target = std::max(lever, g_b.driven ? 0.15f : 0.0f);
        const float tau = target > g_b.rpm ? 0.9f : 1.3f;
        g_b.rpm += (target - g_b.rpm) * (1.0f - std::exp(-std::min(dt, 0.1f) / tau));

        updateWaterHeights(dt);
        const float h = 1.0f / 120.0f;
        g_b.acc += std::min(dt, 0.1f);
        int steps = 0;
        while (g_b.acc >= h && steps < 12) { stepPhysics(h); g_b.acc -= h; ++steps; }
        g_b.stepCount += steps;

        // derived attitude (report / telemetry): roll about the boat's forward axis, pitch the
        // elevation of the bow, heading the compass yaw
        const osg::Vec3 fw = g_b.quaternion * osg::Vec3(0, 0, 1);
        g_b.heading = std::atan2(fw.x(), fw.z());
        g_b.pitch = std::asin(clampf(fw.y(), -1.0f, 1.0f));
        const osg::Vec3 upv = g_b.quaternion * osg::Vec3(0, 1, 0);
        const osg::Vec3 portv = g_b.quaternion * osg::Vec3(1, 0, 0);
        // roll = rotation about the bow axis: +means the port side dips (three: z-up forward)
        g_b.roll = std::atan2(portv.y(), upv.y());
    }

    // ------------------------------------------------------------------ scripted route / input
    static void applyInput(float dt)
    {
        g_b.pathTime += dt;
        // Manual control (TW_BOAT_DRIVE=1): W/S throttle, A/D rudder, E moor/unmoor. N8 adds the
        // first-person helm (player.inc / boat_controller.inc), which takes over through
        // playerControl; TW_BOAT_DRIVE=1 keeps its old behaviour whenever the player is not aboard.
        float thr = 0.0f, st = 0.0f;
        bool driven = g_b.driven;
        if (g_b.playerControl)
        {
            thr = g_b.playerThrottle;
            st = g_b.playerSteer;
            driven = true;
        }
        else if (g_b.pathMode == 2 && !g_b.wps.empty())
        {
            driven = true;
            const osg::Vec2 tgt = g_b.wps[(size_t)g_b.wpIndex];
            const float dx = tgt.x() - g_b.position.x(), dz = tgt.y() - g_b.position.z();
            const float dist = std::sqrt(dx * dx + dz * dz);
            const osg::Vec3 fw = g_b.quaternion * osg::Vec3(0, 0, 1);
            st = clampf(wrapPi(std::atan2(dx, dz) - std::atan2(fw.x(), fw.z())) * 2.0f, -1.0f, 1.0f);
            thr = 0.8f;
            if (dist < 7.0f)
            {
                if (g_b.wpIndex + 1 < (int)g_b.wps.size()) ++g_b.wpIndex;
                else { g_b.pathMode = 0; driven = false; thr = 0.0f; }
            }
        }
        else if (g_b.pathMode == 1)
        {
            driven = true;
            // the demo course: throttle up, then a long S-turn so the wake is seen to unfold
            const float t = g_b.pathTime;
            thr = sat(t / 1.2f);
            st = 0.0f;
            if (t > 3.5f && t < 6.0f) st = 0.55f;
            else if (t >= 6.0f && t < 8.5f) st = -0.55f;
        }
        if (!g_b.playerControl && g_b.keysDrive)
        {
            if (twPlayer::g_in.down(twPlayer::K_W)) { thr = 1.0f; driven = true; }
            if (twPlayer::g_in.down(twPlayer::K_S)) { thr = -0.6f; driven = true; }
            if (twPlayer::g_in.down(twPlayer::K_A)) { st = -1.0f; driven = true; }
            if (twPlayer::g_in.down(twPlayer::K_D)) { st = 1.0f; driven = true; }
            if (twPlayer::g_in.hit(twPlayer::K_E)) g_b.moored = !g_b.moored;
        }
        g_b.driven = driven;
        g_b.throttleTarget = thr;
        g_b.throttle += (thr - g_b.throttle) * (1.0f - std::exp(-dt * 2.2f));
        g_b.steer += (st - g_b.steer) * (1.0f - std::exp(-dt * 1.2f));
        if (driven) g_b.moored = false;
    }

    // M2 N9: the Kelvin wave slopes (wake_sim.inc) that the old decal never had. Included here so
    // it sees the wake noise / hull-map helpers above and g_b.
#include "wake_sim.inc"

    // ------------------------------------------------------------------ wake field
    static void wakeInit(int n, float cell)
    {
        g_b.wN = n;
        g_b.wCell = (int)cell;
        const size_t sz = (size_t)n * (size_t)n;
        g_b.foam.assign(sz, 0.0f);
        g_b.foamN.assign(sz, 0.0f);
        g_b.turb.assign(sz, 0.0f);
        g_b.aer.assign(sz, 0.0f);
        g_b.gen.assign(sz, 0.0f);
        g_b.genTurb.assign(sz, 0.0f);
        g_b.genAer.assign(sz, 0.0f);
        g_b.tex.assign(sz * 4, 0);
        g_b.wInit = false;
        g_b.foamGain = 0.35f;
        g_b.washW0 = 0.6f;
        g_b.sourceGain = 0.72f;
        g_b.wakeTime = 0.0f;
        g_b.wakeIdle = 0.0f;
        g_b.wakeSleep = false;
        g_b.wakeUseOcean = (tw_tune::g_v.wake != 0);
        g_b.wakeSlopesDirty = false;
    }

    static void wakeShift(int dx, int dz)
    {
        const int n = g_b.wN;
        if ((!dx && !dz) || std::abs(dx) >= n || std::abs(dz) >= n) return;
        std::vector<float> tmp((size_t)n * (size_t)n, 0.0f);
        for (int pass = 0; pass < 3; ++pass)
        {
            float* d = (pass == 0) ? &g_b.foam[0] : (pass == 1 ? &g_b.turb[0] : &g_b.aer[0]);
            std::fill(tmp.begin(), tmp.end(), 0.0f);
            for (int z = 0; z < n; ++z)
            {
                const int sz = z + dz;
                if (sz < 0 || sz >= n) continue;
                for (int x = 0; x < n; ++x)
                {
                    const int sx = x + dx;
                    if (sx < 0 || sx >= n) continue;
                    tmp[(size_t)z * n + x] = d[(size_t)sz * n + sx];
                }
            }
            std::memcpy(d, &tmp[0], sizeof(float) * tmp.size());
        }
        g_b.wOx += dx; g_b.wOz += dz;
    }

    static void wakeUpdate(float dt)
    {
        const int n = g_b.wN;
        const float cell = (float)g_b.wCell;
        if (!g_b.wInit)
        {
            g_b.wOx = (int)std::floor(g_b.position.x() / cell) - n / 2;
            g_b.wOz = (int)std::floor(g_b.position.z() / cell) - n / 2;
            g_b.wInit = true;
        }
        else
        {
            const int bx = (int)std::floor(g_b.position.x() / cell) - n / 2;
            const int bz = (int)std::floor(g_b.position.z() / cell) - n / 2;
            int dx = bx - g_b.wOx, dz = bz - g_b.wOz;
            if (dx || dz)
            {
                dx = (int)clampf((float)dx, -(float)(n / 3), (float)(n / 3));
                dz = (int)clampf((float)dz, -(float)(n / 3), (float)(n / 3));
                wakeShift(dx, dz);
            }
        }

        const float speed = std::sqrt(g_b.velocity.x() * g_b.velocity.x()
                                    + g_b.velocity.z() * g_b.velocity.z());
        const float yaw = g_b.heading;
        const float cs = std::cos(yaw), sn = std::sin(yaw);
        const float plane = sstep(speed, 2.0f, 9.0f);
        const float source = g_b.sourceGain * (1.0f + 0.2f * plane);
        const float prop = g_b.driven ? std::fabs(g_b.throttle) * g_b.rpm : 0.0f;
        const float washGen0 = prop * 1.0f + sstep(speed, 1.5f, 7.0f) * 0.5f;
        const float washW = 0.7f + 0.6f * sstep(speed, 2.0f, 9.0f);
        const float bow = sstep(speed, 3.5f, 9.0f);
        g_b.washW0 = washW;
        const float time = g_b.wakeTime;
        const float foamGain = g_b.foamGain;
        const float sourceK = source;

        // ---- deposit: the reference's washGen / bowGen over the patch of water the hull is in
        const int cxMin = (int)std::floor((g_b.position.x() - 14.0f) / cell) - g_b.wOx;
        const int cxMax = (int)std::floor((g_b.position.x() + 14.0f) / cell) - g_b.wOx;
        const int czMin = (int)std::floor((g_b.position.z() - 26.0f) / cell) - g_b.wOz;
        const int czMax = (int)std::floor((g_b.position.z() + 16.0f) / cell) - g_b.wOz;
        for (int iz = std::max(0, czMin); iz <= std::min(n - 1, czMax); ++iz)
        {
            for (int ix = std::max(0, cxMin); ix <= std::min(n - 1, cxMax); ++ix)
            {
                const float px = pxOf(ix, g_b.wOx, cell);
                const float pz = pzOf(iz, g_b.wOz, cell);
                const float relx = px - g_b.position.x();
                const float relz = pz - g_b.position.z();
                const float bx = relx * cs - relz * sn;
                const float bz = relx * sn + relz * cs;
                const float behind = g_b.zAft - bz;
                if (behind < -3.0f || bz > g_b.zBow + 1.0f) continue;
                const float ph = g_b.hull.at(std::fabs(bx), bz);
                const float wW = std::max(behind, 0.0f) * 0.1f + washW;
                const float inWash = sstep(behind, -0.6f, 0.3f) * sstep(behind, 7.0f, 1.5f)
                                   * sstep(std::fabs(bx), wW, wW * 0.3f);
                const float streak = wakeNoise(bx * 1.7f, time * 0.9f);
                const float patchN = wakeNoise(px * 0.45f + time * 0.13f, pz * 0.45f + time * 0.13f);
                const float race = sstep(behind, 7.0f, 0.0f) * 0.9f;
                const float along = px * sn + pz * cs;
                const float across = px * cs - pz * sn;
                const float streaks = wakeNoise(along * 0.12f, across * 0.9f) * 0.7f
                                    + wakeNoise(along * 0.3f + 5.3f, across * 1.9f) * 0.3f;
                const float mottle = clampf((streaks - 0.5f) * 3.2f, -0.85f, 0.85f) + 1.0f;
                const float washGen = inWash * washGen0 * (speed + 1.5f)
                    * (streak * patchN * 0.6f + race + 0.08f)
                    * (mottle + (1.0f - mottle) * sstep(behind, 3.0f, 0.0f) * 0.7f);
                const float outside = 1.0f - sstep(ph, 0.0f, 0.03f);
                const float nearHull = sstep(g_b.hull.at(std::max(std::fabs(bx) - 0.9f, 0.0f), bz), 0.0f, 0.03f);
                const float bowBand = outside * nearHull * sstep(bz, -0.5f, 1.2f) * sstep(bz, 4.2f, 3.2f);
                const float bowGen = bowBand * bow * (speed + 1.0f)
                    * (wakeNoise(bz * 1.5f, time * 3.0f) * 1.4f + 0.1f) * 0.35f;
                // Kelvin arms: the reference lets the steep divergent-wave crests break and inject
                // foam (`brk * 3.0`); the surface height field that makes them break is not
                // simulated here, so the two arms are laid down analytically at the deep-water
                // angle (19.47 deg, tan = 0.354) with the same foam gain and noise break-up.
                const float aft = std::max(behind, 0.0f);
                const float armPos = aft * 0.3541f;
                const float armW = 0.75f + aft * 0.06f;
                const float armD = (std::fabs(bx) - armPos) / armW;
                const float arm = std::exp(-armD * armD) * sstep(aft, 2.0f, 6.0f) * sstep(aft, 48.0f, 20.0f);
                const float brk = arm * sstep(speed, 2.5f, 7.0f)
                    * (0.35f + 0.65f * wakeNoise(aft * 0.35f, bx * 0.9f + time * 0.3f));
                const size_t k = (size_t)iz * n + ix;
                g_b.gen[k] += (washGen + bowGen + brk * 2.5f) * foamGain * dt;
                g_b.genTurb[k] += (inWash * washGen0 * (speed + 1.5f) * 0.5f + brk * 2.0f) * dt;
                const float wA = wW * (wakeNoise(px * 0.22f + time * 0.05f, pz * 0.22f) * 0.8f + 0.8f);
                const float aerBand = sstep(behind, -0.6f, 0.3f) * sstep(behind, 9.0f, 2.0f)
                                    * sstep(std::fabs(bx), wA, wA * 0.2f);
                g_b.genAer[k] += aerBand * washGen0 * (speed + 1.5f)
                    * ((race * 1.2f + 0.15f) * (patchN * 1.3f + streak * 0.5f + 0.1f))
                    * (mottle * mottle * 0.55f) * dt;
            }
        }

        // ---- foam spreading / decay + turbulence + aeration over the whole window
        const float inv2 = 1.0f / (cell * cell);
        float maxFoam = 0.0f;
        for (int iz = 0; iz < n; ++iz)
        {
            for (int ix = 0; ix < n; ++ix)
            {
                const size_t k = (size_t)iz * n + ix;
                const float c = g_b.foam[k];
                const float gen = g_b.gen[k];
                const float aer0 = g_b.aer[k];
                const float cl = g_b.foam[iz * n + ((ix + n - 1) % n)];
                const float cr = g_b.foam[iz * n + ((ix + 1) % n)];
                const float cd = g_b.foam[((iz + n - 1) % n) * n + ix];
                const float cu = g_b.foam[((iz + 1) % n) * n + ix];
                const float lap = (cl + cr + cd + cu - 4.0f * c) * inv2;
                if (c < 1e-4f && gen < 1e-7f && std::fabs(lap) < 1e-6f && aer0 < 1e-4f)
                {
                    g_b.gen[k] = 0.0f; g_b.genTurb[k] = 0.0f; g_b.genAer[k] = 0.0f;
                    continue;
                }
                const float turb = g_b.turb[k];
                const float f0 = std::max(c + lap * std::min(dt * (turb * 0.15f + 0.02f), 0.02f), 0.0f);
                const float wxp = pxOf(ix, g_b.wOx, cell), wzp = pzOf(iz, g_b.wOz, cell);
                const float breakup = wakeNoise(wxp * 0.17f + 13.1f, wzp * 0.17f + 7.3f) * 0.65f
                                    + wakeNoise(wxp * 0.55f + 3.7f, wzp * 0.55f + 1.9f) * 0.35f;
                const float clr = sstep(breakup, 0.3f, 0.72f) * 2.6f + 0.2f;
                const float foam = std::min(f0 * std::exp(-dt * (f0 * f0 * 0.6f + clr / 35.0f)) + gen, 3.0f);
                g_b.foam[k] = foam;
                g_b.turb[k] = std::min(turb * std::exp(-dt / 6.0f) + g_b.genTurb[k], 3.0f);
                const float rise = 0.45f + 0.7f * sstep(breakup, 0.25f, 0.75f);
                g_b.aer[k] = std::min(aer0 * std::exp(-dt * (aer0 * 0.06f + rise / 25.0f)) + g_b.genAer[k], 3.0f);
                g_b.gen[k] = 0.0f; g_b.genTurb[k] = 0.0f; g_b.genAer[k] = 0.0f;
                if (foam > maxFoam) maxFoam = foam;
            }
        }
        g_b.wakeMaxFoam = maxFoam;
        g_b.wakeTime += dt;
    }

    // ------------------------------------------------------------------ wake texture + sheet
    static void wakeTexture()
    {
        const int n = g_b.wN;
        const float cell = (float)g_b.wCell;
        unsigned char* p = &g_b.tex[0];
        // M2 N9: the Kelvin wave slopes (wake_sim.inc) go into B/A. In the old decal mode they are
        // left at the neutral 128 (boatwake.frag only reads r/g, so TW_WAKE=0 is unchanged).
        WakePose pose;
        wakePoseInit(pose);
        const bool slopes = g_b.wakeUseOcean && pose.speedK > 0.0f;
        for (int k = 0; k < n * n; ++k)
        {
            const float f = g_b.foam[k];
            const float a = g_b.aer[k];
            p[k * 4 + 0] = (unsigned char)(sat(f / 2.0f) * 255.0f + 0.5f);
            p[k * 4 + 1] = (unsigned char)(sat(a / 1.4f) * 255.0f + 0.5f);
            p[k * 4 + 2] = 128;
            p[k * 4 + 3] = 128;
        }
        if (slopes)
        {
            for (int iz = 0; iz < n; ++iz)
            {
                const float pz = pzOf(iz, g_b.wOz, cell);
                for (int ix = 0; ix < n; ++ix)
                {
                    const float px = pxOf(ix, g_b.wOx, cell);
                    // the wake wedge lives within ~80 m of the boat; the rest of the 256 m window
                    // stays at the neutral slope (heading-independent distance reject)
                    const float dx = px - pose.px, dz = pz - pose.pz;
                    if (dx * dx + dz * dz > 84.0f * 84.0f) continue;
                    float sx = 0.0f, sz = 0.0f;
                    wakeKelvinSlopes(pose, px, pz, sx, sz);
                    const size_t k = (size_t)iz * n + ix;
                    p[k * 4 + 2] = (unsigned char)(clampf(0.5f + 0.5f * sx, 0.0f, 1.0f) * 255.0f + 0.5f);
                    p[k * 4 + 3] = (unsigned char)(clampf(0.5f + 0.5f * sz, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }
        }
        if (g_b.wakeImg.valid())
        {
            std::memcpy(g_b.wakeImg->data(), p, (size_t)n * (size_t)n * 4);
            g_b.wakeImg->dirty();
        }
        g_b.wakeSlopesDirty = slopes;
    }

    // The boat has stopped: zero the slope channels once so the wake waves do not freeze on the
    // surface while the simulation is asleep (the foam stays and fades through the ocean's own
    // foam decay / the window edge fade; the sheet mode ignores B/A anyway).
    static void wakeClearSlopes()
    {
        if (!g_b.wakeSlopesDirty) return;
        const int n = g_b.wN;
        unsigned char* p = &g_b.tex[0];
        for (int k = 0; k < n * n; ++k) { p[k * 4 + 2] = 128; p[k * 4 + 3] = 128; }
        if (g_b.wakeImg.valid())
        {
            std::memcpy(g_b.wakeImg->data(), p, (size_t)n * (size_t)n * 4);
            g_b.wakeImg->dirty();
        }
        g_b.wakeSlopesDirty = false;
    }

    static void wakeBuildSheet()
    {
        if (!g_b.wakeGeo.valid()) return;
        const int n = g_b.wN;
        const float cell = (float)g_b.wCell;
        const int B = 1;                       // block size in cells (1 m quads)
        const int nb = n / B;
        // 1) which blocks carry foam?
        static std::vector<short> blocks;
        blocks.clear();
        int bxMin = nb, bxMax = -1, bzMin = nb, bzMax = -1;
        for (int bz = 0; bz < nb; ++bz)
        {
            for (int bx = 0; bx < nb; ++bx)
            {
                float mx = 0.0f;
                for (int j = 0; j < B; ++j)
                    for (int i = 0; i < B; ++i)
                    {
                        const float f = g_b.foam[(size_t)(bz * B + j) * n + (bx * B + i)];
                        if (f > mx) mx = f;
                    }
                if (mx < 0.004f) continue;
                blocks.push_back((short)bx); blocks.push_back((short)bz);
                if (bx < bxMin) bxMin = bx;
                if (bx > bxMax) bxMax = bx;
                if (bz < bzMin) bzMin = bz;
                if (bz > bzMax) bzMax = bz;
            }
        }
        const int nbActive = (int)blocks.size() / 2;
        if (nbActive == 0)
        {
            g_b.wakeDraw->setCount(0);
            return;
        }
        if (nbActive > 6000) { blocks.resize(6000 * 2); }

        // 2) coarse water height grid over the active bounding box, bilinear after: a bounded number
        // of queries per frame (each twWaterQuery::sampleAt is ~4 us) instead of one per corner
        const int GSMAX = 6;
        int gsSpacing = 3;
        {
            const int bw = (bxMax - bxMin + 1) * B + 2 * GSMAX;
            const int bh = (bzMax - bzMin + 1) * B + 2 * GSMAX;
            const int area = bw * bh;
            gsSpacing = std::max(3, (int)std::ceil(std::sqrt((float)area / 160.0f)));
        }
        const int GS = gsSpacing;
        const int gx0 = bxMin * B - GS, gx1 = bxMax * B + GS;
        const int gz0 = bzMin * B - GS, gz1 = bzMax * B + GS;
        static std::vector<float> gh;
        static int gnx = 0, gnz = 0, gox = 0, goz = 0, gsp = GS;
        const int nxg = (gx1 - gx0) / GS + 2, nzg = (gz1 - gz0) / GS + 2;
        gh.assign((size_t)nxg * nzg, 0.0f);
        for (int j = 0; j < nzg; ++j)
            for (int i = 0; i < nxg; ++i)
            {
                const int cx = gx0 + i * GS, cz = gz0 + j * GS;
                const float rx = pxOf(cx, g_b.wOx, cell), rz = pzOf(cz, g_b.wOz, cell);
                gh[(size_t)j * nxg + i] = twWaterQuery::heightAt(-rx, rz);
            }
        gnx = nxg; gnz = nzg; gox = gx0; goz = gz0; gsp = GS;
        // height at a cell-space point (cx, cz in cells, fractional), local up
        struct HeightAt
        {
            static float at(const std::vector<float>& g, int nxg, int nzg, int gx0, int gz0,
                            int sp, float cx, float cz)
            {
                const float u = (cx - gx0) / (float)sp;
                const float v = (cz - gz0) / (float)sp;
                const float uu = clampf(u, 0.0f, (float)(nxg - 1) - 1e-3f);
                const float vv = clampf(v, 0.0f, (float)(nzg - 1) - 1e-3f);
                const int i0 = (int)uu, j0 = (int)vv;
                const float fu = uu - i0, fv = vv - j0;
                const float a = g[(size_t)j0 * nxg + i0], b = g[(size_t)j0 * nxg + i0 + 1];
                const float c = g[(size_t)(j0 + 1) * nxg + i0], e = g[(size_t)(j0 + 1) * nxg + i0 + 1];
                return (a + (b - a) * fu) * (1.0f - fv) + (c + (e - c) * fu) * fv;
            }
        };

        osg::Vec3* V = &(*g_b.wakeV)[0];
        osg::Vec2* T = &(*g_b.wakeUV)[0];
        osg::Vec4* C = &(*g_b.wakeC)[0];
        int nV = 0;
        static const float CO[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        static const int TRI[6] = { 0, 1, 2, 0, 2, 3 };
        const int maxV = (int)g_b.wakeV->size();
        for (int b = 0; b < nbActive; ++b)
        {
            const int bx = blocks[(size_t)b * 2], bz = blocks[(size_t)b * 2 + 1];
            if (nV + 6 > maxV) break;
            // foam strength of the block (for the vertex alpha)
            float mx = 0.0f;
            for (int j = 0; j < B; ++j)
                for (int i = 0; i < B; ++i)
                    mx = std::max(mx, g_b.foam[(size_t)(bz * B + j) * n + (bx * B + i)]);
            const float strength = 1.0f;   // the field texture already falls off smoothly
            for (int k = 0; k < 6; ++k)
            {
                const int ci = TRI[k];
                const float cx = (float)(bx * B) + CO[ci][0] * B;
                const float cz = (float)(bz * B) + CO[ci][1] * B;
                const float rx = ((float)g_b.wOx + cx + 0.5f) * cell;
                const float rz = ((float)g_b.wOz + cz + 0.5f) * cell;
                const float h = HeightAt::at(gh, gnx, gnz, gox, goz, gsp, cx, cz) + 0.30f;
                V[nV].set(-rx, rz, h);
                T[nV].set(((float)bx * B + CO[ci][0] * B) / (float)n,
                          ((float)bz * B + CO[ci][1] * B) / (float)n);
                C[nV].set(1.0f, 1.0f, 1.0f, strength);
                ++nV;
            }
        }
        g_b.wakeDraw->setCount(nV);
        if (nV > 0)
        {
            g_b.wakeV->dirty();
            g_b.wakeUV->dirty();
            g_b.wakeC->dirty();
        }
    }

    // ------------------------------------------------------------------ spray (BoatSpray.js)
    static float sprayHalfBeam(float z, float y)
    {
        const float sheer = g_b.sySheerAft + (g_b.sySheerStem - g_b.sySheerAft)
                          * clampf((z - g_b.szAft) / (g_b.szStem - g_b.szAft), 0.0f, 1.0f);
        const float f = clampf(y / std::max(sheer, 0.1f), 0.0f, 1.0f);
        const float zSh = g_b.swlShoulder + (g_b.szShoulder - g_b.swlShoulder) * f;
        const float zSt = g_b.swlStem + (g_b.szStem - g_b.swlStem) * f;
        const float HB = g_b.swlHalfBeam + (g_b.sHalfBeam - g_b.swlHalfBeam) * f;
        if (z >= zSt) return 0.0f;
        const float e = clampf((z - zSh) / std::max(zSt - zSh, 0.01f), 0.0f, 1.0f);
        return HB * std::sqrt(std::max(1.0f - e * e, 0.02f));
    }

    // local-frame emitter (twSpray::emitOne takes the scene's z-up coordinates)
    static void emitRef(const osg::Vec3& pRef, const osg::Vec3& vRef, float size, int kind, float life)
    {
        const osg::Vec3 p = toLocal(pRef);
        const osg::Vec3 v = toLocal(vRef);
        twSpray::emitOne(p.x(), p.y(), p.z(), v.x(), v.y(), v.z(), size, (float)kind, life);
    }

    static void updateSpray(float dt)
    {
        const int SEMI = 8192;
        if (g_b.contacts.empty()) return;
        const osg::Vec3 fwd = g_b.quaternion * osg::Vec3(0, 0, 1);
        const float speed = std::max(g_b.velocity * fwd, 0.0f);
        dt = std::min(dt, 1.0f / 20.0f);

        // ---- contacts: normal speed, immersion rate, demand
        float totalDemand = 0.0f;
        for (size_t i = 0; i < g_b.contacts.size(); ++i)
        {
            SprayContact& c = g_b.contacts[i];
            const osg::Vec3 mid = (c.a + c.b) * 0.5f;
            const osg::Vec3 mw = worldOf(mid);
            const float hw = sampleWaterAt(mw);
            const float depth = hw - mw.y();
            const float rate = c.primed ? (depth - c.depth) / dt : 0.0f;
            c.rate += (rate - c.rate) * std::min(1.0f, dt / 0.03f);
            c.depth = depth;
            c.primed = true;
            c.wet = sstep(depth, -0.35f, -0.08f) * (1.0f - sstep(depth, 0.7f, 1.1f));
            const osg::Vec3 r = mw - g_b.position;
            const osg::Vec3 w = (g_b.angular ^ r) + g_b.velocity;
            c.vel = w;
            c.nrmW = g_b.quaternion * c.n;
            c.nrmW.y() = 0.0f;
            if (c.nrmW.length2() > 1e-8f) c.nrmW.normalize();
            c.hw = hw;
            const float vn = std::max(0.0f, w.x() * c.nrmW.x() + w.z() * c.nrmW.z());
            c.rV = std::min(30.0f, std::max(0.0f, vn - 0.4f) * 1.6f);
            c.rI = std::min(30.0f, std::max(0.0f, c.rate - 0.6f) * 1.2f);
            c.demandV = c.len * c.rV * 1.0f * c.wet;
            c.demandI = c.len * c.rI * 3.0f * c.wet * (0.15f + 0.85f * sstep(speed, 2.0f, 6.0f));
            totalDemand += c.demandV + c.demandI;
        }

        const float EMIT_RATE = 300.0f;
        const float MAX_PER_FRAME = 150.0f;
        const float budget = std::min(1.0f, MAX_PER_FRAME / std::max(1e-6f, totalDemand * EMIT_RATE * dt * 1.3f));
        const float making = sstep(speed, 3.0f, 6.0f);
        // per side: the segment that throws most also throws the sheet, ligaments and white water
        int bestIdx[2] = { -1, -1 };
        float bestD[2] = { 0.0f, 0.0f };
        float sideN[2] = { 0.0f, 0.0f };
        for (size_t i = 0; i < g_b.contacts.size(); ++i)
        {
            SprayContact& c = g_b.contacts[i];
            const float d = c.demandV + c.demandI;
            const int si = c.side > 0 ? 0 : 1;
            c.nEmit = d * EMIT_RATE * dt * budget;
            sideN[si] += c.nEmit;
            if (d > bestD[si]) { bestD[si] = d; bestIdx[si] = (int)i; }
        }

        for (size_t i = 0; i < g_b.contacts.size(); ++i)
        {
            SprayContact& c = g_b.contacts[i];
            if (c.demandV + c.demandI <= 1e-4f) continue;
            const float n = c.nEmit;
            const float imp = c.demandI / (c.demandV + c.demandI);
            const float r = c.rV * (1.0f - imp) + c.rI * imp;
            const float vn = c.vel.x() * c.nrmW.x() + c.vel.z() * c.nrmW.z();
            osg::Vec3 v = c.vel - c.nrmW * vn;
            v *= 0.6f;
            v.y() = c.vel.y() * 0.3f;
            const float up = c.rV * 0.55f * (1.0f - imp) + c.rI * 1.15f * imp;
            v += c.nrmW * (0.8f * r + 0.4f);
            v.y() += up;
            const float rise = std::min(0.5f, (vn * vn) / (2.0f * GRAV) * 0.5f);
            // the contacts are in the boat frame -> the emitter is the *world* midpoint
            const osg::Vec3 mid = (c.a + c.b) * 0.5f;
            const osg::Vec3 mw = worldOf(mid);
            osg::Vec3 p = mw;
            p.y() = c.hw + rise;
            const float spread = (0.3f * std::sqrt(0.65f * r * 0.65f * r + up * up) + 0.15f);
            const float life = 0.8f * (1.0f - imp) + 1.4f * imp;
            // drops from every wetted segment
            c.carry[0] += n;
            int m = (int)std::floor(c.carry[0]);
            c.carry[0] -= (float)m;
            if (const char* dbg2 = std::getenv("TW_BOATDBG2"))
            {
                static int dbgN = 0;
                if (dbg2[0] == '1' && (dbgN++ % 45) == 0)
                {
                    const osg::Vec3 lp = toLocal(p), lv = toLocal(v);
                    OSG_NOTICE << "[Tidewater] boat spray: contact " << i << " side " << c.side
                               << " n " << n << " rV " << c.rV << " rI " << c.rI
                               << " wet " << c.wet << " hw " << c.hw
                               << " emit p(local) " << lp << " v(local) " << lv
                               << " up " << up << " speed " << speed << std::endl;
                }
            }
            if (m > 0)
            {
                if (m > 60) m = 60;
                for (int k = 0; k < m; ++k)
                {
                    osg::Vec3 vv = v;
                    vv.x() += (brand() - 0.5f) * 2.0f * spread;
                    vv.z() += (brand() - 0.5f) * 2.0f * spread;
                    vv.y() += (brand() - 0.5f) * spread;
                    emitRef(p, vv, 0.005f + 0.0006f * r, twSpray::DROPLET, life);
                    ++g_b.sprayEmitted;
                }
            }
            const int si = c.side > 0 ? 0 : 1;
            if (bestIdx[si] != (int)i) continue;
            const float N = sideN[si];
            // a few fragments of the clear sheet at the root (re-mapped to SPRAY: the local pool
            // has no separate sheet kind), sized to read at 15-40 m
            c.carry[1] += N * 0.16f * making;
            m = (int)std::floor(c.carry[1]); c.carry[1] -= (float)m;
            for (int k = 0; k < m; ++k)
            {
                osg::Vec3 vv = v; vv.y() += 0.3f;
                emitRef(p, vv, 0.30f + 0.02f * r, twSpray::SPRAY, 0.45f);
                ++g_b.sprayEmitted;
            }
            // ligaments torn off the sheet: the readable blobs of water
            c.carry[2] += N * 0.30f * sstep(r, 1.0f, 5.0f);
            m = (int)std::floor(c.carry[2]); c.carry[2] -= (float)m;
            for (int k = 0; k < m; ++k)
            {
                osg::Vec3 vv = v;
                vv.x() += (brand() - 0.5f) * spread;
                vv.z() += (brand() - 0.5f) * spread;
                emitRef(p, vv, 0.012f + 0.0012f * r, twSpray::LIGAMENT, life);
                ++g_b.sprayEmitted;
            }
            // white water on impacts
            c.carry[3] += N * (0.06f * imp * sstep(c.rI, 1.5f, 5.0f) + 0.06f) * making;
            m = (int)std::floor(c.carry[3]); c.carry[3] -= (float)m;
            for (int k = 0; k < m; ++k)
            {
                osg::Vec3 vv = v; vv.y() += 0.2f;
                emitRef(p, vv, 0.10f + 0.008f * r, twSpray::SPRAY, 0.6f + 0.4f * imp);
                ++g_b.sprayEmitted;
            }
            // a fine mist the relative wind carries aft
            c.carry[4] += N * (0.04f * imp + 0.03f) * making;
            m = (int)std::floor(c.carry[4]); c.carry[4] -= (float)m;
            for (int k = 0; k < m; ++k)
            {
                osg::Vec3 vv = v * 0.6f;
                emitRef(p, vv, 0.45f, twSpray::MIST, 2.0f);
                ++g_b.sprayEmitted;
            }
        }

        // ---- propeller race: drops kicked up when the churn is near the surface
        {
            const osg::Vec3 propW = worldOf(g_b.propeller);
            const float propDepth = sampleWaterAt(propW) - propW.y();
            const float activity = (g_b.driven && propDepth > -0.2f)
                ? std::sqrt(std::fabs(g_b.thrust) / 1000.0f) * std::exp(-std::max(propDepth, 0.0f) / 0.45f) : 0.0f;
            if (activity > 0.05f)
            {
                const osg::Vec3 stern = worldOf(osg::Vec3(0.0f, 0.05f, g_b.wlStart + 0.1f));
                if (sampleWaterAt(stern) - stern.y() > -0.3f)
                {
                    g_b.sprayAcc += activity * 45.0f * dt;
                    int m = (int)std::floor(g_b.sprayAcc);
                    g_b.sprayAcc -= (float)m;
                    const float dirS = (g_b.thrust != 0.0f ? (g_b.thrust > 0.0f ? 1.0f : -1.0f)
                                                         : (g_b.throttle >= 0.0f ? 1.0f : -1.0f));
                    osg::Vec3 v = g_b.velocity * 0.6f - fwd * ((0.8f + activity * 0.6f) * dirS);
                    v.y() = 0.5f + activity * 0.5f;
                    for (int k = 0; k < m && k < 40; ++k)
                    {
                        osg::Vec3 vv = v;
                        vv.x() += (brand() - 0.5f) * 1.6f;
                        vv.z() += (brand() - 0.5f) * 1.6f;
                        emitRef(stern, vv, 0.005f, twSpray::DROPLET, 0.8f);
                        ++g_b.sprayEmitted;
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------ per-frame apply
    static void applyPose()
    {
        if (!g_b.root.valid()) return;
        // local = M * ref, R_local = M * R_ref * M
        const osg::Matrixd M(-1.0, 0.0, 0.0, 0.0,
                            0.0, 0.0, 1.0, 0.0,
                            0.0, 1.0, 0.0, 0.0,
                            0.0, 0.0, 0.0, 1.0);
        osg::Matrixd R; R.makeRotate(g_b.quaternion);
        const osg::Vec3 lp = toLocal(g_b.position);
        osg::Matrixd world = M * R * M;
        world.setTrans(lp);
        g_b.root->setMatrix(world);

        // animated parts: rotate about the reference pivot/axis in the boat frame
        for (size_t i = 0; i < g_b.meshes.size(); ++i)
        {
            MeshDef& m = g_b.meshes[i];
            if (!m.animated || !m.mt.valid()) continue;
            float ang = 0.0f;
            if (!std::strcmp(m.name, "boat-wheel")) ang = g_b.wheelAngle;
            else if (!std::strcmp(m.name, "boat-throttle")) ang = g_b.throttleAngle;
            else if (!std::strcmp(m.name, "boat-radar")) ang = g_b.radarAngle;
            else if (!std::strcmp(m.name, "boat-propeller")) ang = g_b.propAngle;
            else if (!std::strcmp(m.name, "boat-rudder")) ang = g_b.rudderAngle;
            osg::Matrixd T = osg::Matrixd::translate(m.pivot) * osg::Matrixd::rotate(ang, m.axis)
                           * osg::Matrixd::translate(-m.pivot);
            m.mt->setMatrix(T);
        }
        // the shader's world matrix (per mesh, because each animated part rotates)
        for (size_t i = 0; i < g_b.meshes.size(); ++i)
        {
            MeshDef& m = g_b.meshes[i];
            if (!m.uM.valid()) continue;
            osg::Matrixd mm = world;
            if (m.animated && m.mt.valid()) mm = world * m.mt->getMatrix();
            m.uM->set(mm);
        }
    }

    static void update(float dt, const osg::Vec3& eye, float level)
    {
        if (!g_b.ready) return;
        applyInput(dt);
        // part animation (BoatModel.update): the propeller saturates at ~5 rev/s, radar at 24 rpm
        const float rps = g_b.rpm * 2400.0f / 60.0f;
        const float shown = 5.0f * std::tanh(rps / 5.0f);
        g_b.propAngle = std::fmod(g_b.propAngle + shown * 2.0f * PI_F * dt, 2.0f * PI_F);
        g_b.radarAngle = std::fmod(g_b.radarAngle + 24.0f / 60.0f * 2.0f * PI_F * dt, 2.0f * PI_F);
        g_b.wheelAngle = -g_b.steer * 0.75f * 2.0f * PI_F;
        g_b.rudderAngle = -g_b.steer * g_b.rudderMaxAngle;
        g_b.throttleAngle = g_b.throttle * 0.6f;
        applyPose();

        // WakeSim.update: the simulation sleeps while the boat sits still (the reference sleeps
        // after 40 s of calm; here 3 s, and the sheet is simply empty meanwhile)
        {
            const bool moving = g_b.speed > 0.5f || (g_b.driven && std::fabs(g_b.throttle) > 0.04f);
            g_b.wakeIdle = moving ? 0.0f : g_b.wakeIdle + dt;
            g_b.wakeSleep = g_b.wakeIdle > 3.0f;
        }
        if (!g_b.wakeSleep)
        {
            wakeUpdate(dt);
            wakeTexture();
            // TW_WAKE=1 (default): the field is consumed by ocean.frag (normal / foam / aeration);
            // the old decal sheet is not built at all (it also saved the per-frame water-height
            // queries and the 6k-quad rebuild). TW_WAKE=0 keeps the sheet, exactly as before.
            if (!g_b.wakeUseOcean) wakeBuildSheet();
        }
        else
        {
            wakeClearSlopes();
            if (g_b.wakeDraw.valid() && g_b.wakeDraw->getCount() > 0)
                g_b.wakeDraw->setCount(0);
        }
        // the ocean's wake window (world origin + 1/size); origin moves only when the window scrolls
        if (g_b.uWakeRect.valid() && g_b.wInit)
        {
            const float cell = (float)g_b.wCell;
            g_b.uWakeRect->set(osg::Vec4((float)g_b.wOx * cell, (float)g_b.wOz * cell,
                                         1.0f / ((float)g_b.wN * cell), 0.0f));
        }
        updateSpray(dt);
        // TW_BOATDBG=<prefix>: dump the foam field (8-bit PGM) once per second for inspection
        if (const char* dbg = std::getenv("TW_BOATDBG"))
        {
            static int dbgFrame = 0;
            if (dbg[0] && (dbgFrame++ % 60) == 0)
            {
                char path[512];
                std::snprintf(path, sizeof(path), "%s_%04d.pgm", dbg, g_b.stepCount / 120);
                FILE* fp = std::fopen(path, "wb");
                if (fp)
                {
                    std::fprintf(fp, "P5\n%d %d\n255\n", g_b.wN, g_b.wN);
                    for (int k = 0; k < g_b.wN * g_b.wN; ++k)
                    {
                        const int v = (int)(sat(g_b.foam[k] / 2.0f) * 255.0f);
                        std::fputc(v, fp);
                    }
                    std::fclose(fp);
                }
            }
        }

        // the sheet's alpha must also fade at the window edge (the reference fades the whole
        // field long before the window ends)
        if (g_b.wakeImg.valid())
        {
            // the image is dirty; the texture re-uploads on the next draw
        }

        // ---- telemetry (TW_BOATLOG, 60 Hz)
        if (g_b.log)
        {
            const osg::Vec3 lp = toLocal(g_b.position);
            std::fprintf(g_b.log,
                "%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d\n",
                g_b.logT, lp.x(), lp.y(), lp.z(),
                g_b.quaternion.w(), g_b.quaternion.x(), g_b.quaternion.y(), g_b.quaternion.z(),
                g_b.roll, g_b.pitch, g_b.heading, g_b.speed, g_b.throttle, g_b.steer, g_b.rpm,
                g_b.wakeMaxFoam, g_b.hEff.empty() ? 0.0f : g_b.hEff[16], g_b.sprayEmitted);
            g_b.logT += dt;
        }
    }

    // ------------------------------------------------------------------ nodes
    static void makeWakeNode()
    {
        const int WN = g_b.wN;
        g_b.wakeImg = new osg::Image;
        g_b.wakeImg->allocateImage(WN, WN, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        std::memcpy(g_b.wakeImg->data(), &g_b.tex[0], (size_t)WN * WN * 4);
        g_b.wakeTex = new osg::Texture2D(g_b.wakeImg.get());
        g_b.wakeTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        g_b.wakeTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        g_b.wakeTex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
        g_b.wakeTex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
        g_b.wakeTex->setResizeNonPowerOfTwoHint(false);
        g_b.wakeTex->setDataVariance(osg::Object::DYNAMIC);

        const int MAXQ = 6500;
        g_b.wakeV = new osg::Vec3Array(MAXQ * 6);
        g_b.wakeUV = new osg::Vec2Array(MAXQ * 6);
        g_b.wakeC = new osg::Vec4Array(MAXQ * 6);
        g_b.wakeV->setDataVariance(osg::Object::DYNAMIC);
        g_b.wakeUV->setDataVariance(osg::Object::DYNAMIC);
        g_b.wakeC->setDataVariance(osg::Object::DYNAMIC);
        g_b.wakeDraw = new osg::DrawArrays(GL_TRIANGLES, 0, 0);
        g_b.wakeGeo = new osg::Geometry;
        g_b.wakeGeo->setUseDisplayList(false);
        g_b.wakeGeo->setUseVertexBufferObjects(false);
        g_b.wakeGeo->setVertexArray(g_b.wakeV.get());
        g_b.wakeGeo->setTexCoordArray(0, g_b.wakeUV.get());
        g_b.wakeGeo->setColorArray(g_b.wakeC.get(), osg::Array::BIND_PER_VERTEX);
        g_b.wakeGeo->addPrimitiveSet(g_b.wakeDraw.get());
        g_b.wakeGeode = new osg::Geode;
        g_b.wakeGeode->setName("TwBoatWake");
        g_b.wakeGeode->addDrawable(g_b.wakeGeo.get());
        osg::StateSet* ws = g_b.wakeGeode->getOrCreateStateSet();
        osg::Program* wp = createProgram("boatwake.vert", "boatwake.frag");
        if (wp) ws->setAttributeAndModes(wp, osg::StateAttribute::ON);
        applyCommonUniforms(ws);
        ws->setMode(GL_BLEND, osg::StateAttribute::ON);
        ws->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
        ws->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        ws->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
        ws->setRenderBinDetails(6, "RenderBin");
        ws->addUniform(new osg::Uniform("boatWakeTex", 26));
        ws->setTextureAttributeAndModes(26, g_b.wakeTex.get(), osg::StateAttribute::ON);
        if (g_tex.foamPattern.valid())
        {
            ws->addUniform(new osg::Uniform("boatFoam", 27));
            ws->setTextureAttributeAndModes(27, g_tex.foamPattern.get(), osg::StateAttribute::ON);
        }
        g_b.wakeGeode->setNodeMask(0xffffffffu);
    }

    static osg::Node* create(const std::string& dir)
    {
        if (!loadGeometry(dir)) return NULL;
        loadHullMap(dir);
        loadSamples(dir);
        loadHydro(dir);
        loadSpray(dir);
        OSG_NOTICE << "[Tidewater] boat: " << g_b.samples.size() << " hull samples, "
                   << g_b.contacts.size() << " spray contacts, hull map "
                   << g_b.hull.nx << "x" << g_b.hull.nz << std::endl;

        // ---- root / meshes
        g_b.group = new osg::Group;
        g_b.group->setName("TwBoat");
        g_b.root = new osg::MatrixTransform;
        g_b.root->setName("TwBoatRoot");
        g_b.group->addChild(g_b.root.get());

        // M2 N9: TW_BOATMAT=0 restores the P15 shading (vColor albedo + rough only, no shadow /
        // clearcoat / glass / emissive); default 1 uses the reference's material split below.
        g_b.uBoatMat = new osg::Uniform("twBoatMat", tw_tune::g_v.boatMat ? 1.0f : 0.0f);
        osg::ref_ptr<osg::Program> program = createProgram("boat.vert", "boat.frag");
        for (size_t i = 0; i < g_b.meshes.size(); ++i)
        {
            MeshDef& m = g_b.meshes[i];
            osg::ref_ptr<osg::Vec3Array> pos = new osg::Vec3Array(m.nv);
            osg::ref_ptr<osg::Vec3Array> nrm = new osg::Vec3Array(m.nv);
            osg::ref_ptr<osg::Vec2Array> uv = new osg::Vec2Array(m.nv);
            osg::ref_ptr<osg::Vec4Array> col = new osg::Vec4Array(m.nv);   // rgb = albedo, a = rough
            // M2 N9: the reference's aux attribute (rough, metal, pattern, anim) -- the P15 port
            // dropped metal/pattern here, which is why every material lit as rough paint. Bound as
            // texcoord 1 (osg_MultiTexCoord1); osg_Color stays albedo + rough for the fallback.
            osg::ref_ptr<osg::Vec4Array> aux = new osg::Vec4Array(m.nv);
            for (int k = 0; k < m.nv; ++k)
            {
                const float* v = m.verts + (size_t)k * 15;
                (*pos)[k].set(v[0], v[1], v[2]);
                (*nrm)[k].set(v[3], v[4], v[5]);
                (*uv)[k].set(v[6], v[7]);
                (*col)[k].set(std::max(v[8], 0.0f), std::max(v[9], 0.0f), std::max(v[10], 0.0f),
                              clampf(v[11], 0.04f, 1.0f));
                (*aux)[k].set(clampf(v[11], 0.0f, 1.0f), clampf(v[12], 0.0f, 1.0f),
                              v[13], v[14]);
            }
            int kind = 3;                 // fittings: metal / painted metal / plastics / rope / flag
            if (!std::strcmp(m.name, "boat-hull")) kind = 0;
            else if (!std::strcmp(m.name, "boat-gelcoat")) kind = 1;
            else if (!std::strcmp(m.name, "boat-wood")) kind = 2;
            else if (!std::strcmp(m.name, "boat-fittings")) kind = 3;
            else if (!std::strcmp(m.name, "boat-trap")) kind = 4;
            else if (!std::strcmp(m.name, "boat-glow")) kind = 5;
            else if (!std::strcmp(m.name, "boat-glass")) kind = 6;
            osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
            idx->reserve((size_t)m.ni);
            for (int k = 0; k < m.ni; ++k) idx->push_back(m.idx[k]);

            osg::ref_ptr<osg::Geometry> geo = new osg::Geometry;
            geo->setUseDisplayList(false);
            geo->setUseVertexBufferObjects(true);
            geo->setVertexArray(pos.get());
            geo->setNormalArray(nrm.get(), osg::Array::BIND_PER_VERTEX);
            geo->setTexCoordArray(0, uv.get());
            geo->setTexCoordArray(1, aux.get());
            geo->setColorArray(col.get(), osg::Array::BIND_PER_VERTEX);
            geo->addPrimitiveSet(idx.get());
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName(m.name);
            geode->addDrawable(geo.get());
            osg::StateSet* ss = geode->getOrCreateStateSet();
            if (program.valid()) ss->setAttributeAndModes(program.get(), osg::StateAttribute::ON);
            applyCommonUniforms(ss);
            g_b.uBoatKind.push_back(new osg::Uniform("boatKind", (float)kind));
            ss->addUniform(g_b.uBoatKind.back().get());
            if (g_b.uBoatMat.valid()) ss->addUniform(g_b.uBoatMat.get());
            // boat-glass: the reference is a transparent, high-reflection dielectric (opacity
            // 0.16-0.38, depthWrite off, double sided). Draw it in its own blended bin after the
            // opaque boat + ocean + spray-sheet bins so the cabin interior shows through and the
            // windows read as glazing instead of an opaque white panel.
            if (kind == 6)
            {
                ss->setMode(GL_BLEND, osg::StateAttribute::ON);
                ss->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
                ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, false));
                ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
                ss->setRenderBinDetails(7, "RenderBin");
            }
            m.uM = new osg::Uniform("boatM", osg::Matrixf());
            ss->addUniform(m.uM.get());
            m.mt = new osg::MatrixTransform;
            m.mt->setName(std::string(m.name) + "_mt");
            m.mt->addChild(geode.get());
            g_b.root->addChild(m.mt.get());
        }

        // ---- wake sheet + field
        wakeInit(256, 1.0f);
        makeWakeNode();
        g_b.wakeTex->setImage(g_b.wakeImg.get());

        // ---- initial state: moored at WORLD.boatDock (64.5, 0, 36.5), heading 0 (bow south)
        g_b.position.set(64.5f, 0.0f, 36.5f);
        g_b.quaternion = osg::Quat(0.0f, osg::Vec3(0, 1, 0));
        g_b.moorAnchor = g_b.position;
        g_b.moorHeading = 0.0f;
        g_b.moored = true;
        g_b.driven = false;
        g_b.throttle = g_b.steer = g_b.rpm = 0.0f;
        g_b.hasWater = false;
        g_b.playerControl = false;
        g_b.playerThrottle = g_b.playerSteer = 0.0f;
        const int ns = (int)g_b.samples.size();
        g_b.waterH.assign(ns, 0.0f); g_b.waterV.assign(ns, 0.0f); g_b.waterOff.assign(ns, 0.0f);
        g_b.hEff.assign(ns, 0.0f); g_b.qx.assign(ns, 0.0f); g_b.qz.assign(ns, 0.0f);
        g_b.gx.assign(ns, 0.0f); g_b.gz.assign(ns, 0.0f);

        if (const char* p = std::getenv("TW_BOAT_PATH"))
        {
            if (p[0] && p[0] != '0')
            {
                if (!std::strcmp(p, "sea") || !std::strcmp(p, "curve"))
                {
                    g_b.pathMode = 1;
                    g_b.pathTime = 0.0f;
                }
                else
                {
                    // waypoints in reference coordinates: "x0,z0;x1,z1;..."
                    g_b.pathMode = 2;
                    std::string s(p);
                    size_t pos = 0;
                    while (pos < s.size())
                    {
                        size_t semi = s.find(';', pos);
                        std::string item = s.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
                        pos = (semi == std::string::npos) ? s.size() : semi + 1;
                        float x = 0, z = 0;
                        if (std::sscanf(item.c_str(), "%f,%f", &x, &z) == 2)
                            g_b.wps.push_back(osg::Vec2(x, z));
                    }
                    if (g_b.wps.empty()) g_b.pathMode = 0;
                }
                OSG_NOTICE << "[Tidewater] boat path mode " << g_b.pathMode << ", "
                           << g_b.wps.size() << " waypoints" << std::endl;
            }
        }
        if (const char* kd = std::getenv("TW_BOAT_DRIVE")) g_b.keysDrive = (kd[0] == '1');
        if (const char* lg = std::getenv("TW_BOATLOG"))
        {
            if (lg[0]) g_b.log = std::fopen(lg, "w");
            if (g_b.log)
                std::fprintf(g_b.log, "t,px,py,pz,qw,qx,qy,qz,roll,pitch,heading,speed,throttle,steer,rpm,foam,water16,spray\n");
        }

        // settle the hull on the water at load (2 s at 60 Hz) so the first rendered frame is not a
        // drop from y = 0. The reference does the same through its own first frames.
        g_b.ready = true;
        twWaterQuery::setFrame(0.0f, 0.0f);
        for (int i = 0; i < 120; ++i) step(1.0f / 60.0f);
        // TW_BOAT_SKIP=<s>: run the route (and its wake) forward before the first rendered frame so a
        // sequence can start mid-course, exactly like TW_WHALE_SKIP.
        if (const char* sk = std::getenv("TW_BOAT_SKIP"))
        {
            const float secs = (float)std::atof(sk);
            const int n = (int)(secs * 60.0f);
            for (int i = 0; i < n; ++i)
            {
                applyInput(1.0f / 60.0f);
                step(1.0f / 60.0f);
                wakeUpdate(1.0f / 60.0f);
            }
            wakeTexture();
            OSG_NOTICE << "[Tidewater] boat skipped " << secs << " s: pos " << g_b.position
                       << " speed " << g_b.speed << " wakeFoam " << g_b.wakeMaxFoam << std::endl;
        }
        applyPose();
        OSG_NOTICE << "[Tidewater] boat pose (reference frame): " << g_b.position
                   << " heading " << g_b.heading << " roll " << g_b.roll
                   << " pitch " << g_b.pitch << std::endl;
        return g_b.group.get();
    }

    static osg::Node* wakeNode() { return g_b.wakeGeode.get(); }
    static bool wakeUseOcean() { return g_b.wakeUseOcean; }

    // M2 N9: hand the ported wake field to the ocean material. Called from tidewater_main.cpp right
    // after the boat (and the ocean StateSet) exist. Unit 29 is free on the ocean StateSet: 0/1
    // height + waves, 2-4 shadows, 17/21/22 clouds, 23 shore field, 24 wave derivatives, 25 foam
    // atlas, 26 sky-view LUT, 27/28 scene copy, 30 shore state.
    static void bindOceanWake(osg::StateSet* ss)
    {
        if (!ss || !g_b.wakeUseOcean || !g_b.wakeTex.valid()) return;
        const int WU = 29;
        if (!g_b.uWakeRect.valid())
            g_b.uWakeRect = new osg::Uniform("twWakeRect", osg::Vec4(0.0f, 0.0f, 1.0f / 256.0f, 0.0f));
        g_b.uWakeRect->setDataVariance(osg::Object::DYNAMIC);
        ss->addUniform(new osg::Uniform("wakeTex", WU));
        ss->addUniform(new osg::Uniform("twWake", 1.0f));
        ss->addUniform(g_b.uWakeRect.get());
        ss->setTextureAttributeAndModes(WU, g_b.wakeTex.get(), osg::StateAttribute::ON);
    }

    static void cameraFollow(osg::Camera* cam, const char* spec)
    {
        if (!g_b.ready || !cam) return;
        float dist = 14.0f, az = 12.0f, h = 4.5f;
        std::sscanf(spec, "%f,%f,%f", &dist, &az, &h);
        const osg::Vec3 lp = toLocal(g_b.position);
        const osg::Vec3 fw = toLocal(g_b.quaternion * osg::Vec3(0, 0, 1));
        const float yaw = std::atan2(fw.y(), fw.x());
        const float a = yaw + PI_F + az * DEG;
        osg::Vec3 eye(lp.x() + std::cos(a) * dist, lp.y() + std::sin(a) * dist, lp.z() + h);
        osg::Vec3 tgt = lp + osg::Vec3(0, 0, 1.2f);
        cam->setViewMatrixAsLookAt(eye, tgt, osg::Vec3(0, 0, 1));
    }

    // First person: the helm view. cameraFollow always looks at the boat, which at close range is
    // the inside of the hull; this one puts the eye above the deck at the wheel and looks along the
    // boat's own forward axis.
    static void cameraFirstPerson(osg::Camera* cam)
    {
        if (!g_b.ready || !cam) return;
        const osg::Vec3 lp = toLocal(g_b.position);
        const osg::Vec3 fw = toLocal(g_b.quaternion * osg::Vec3(0, 0, 1));
        const osg::Vec3 eye = lp + osg::Vec3(0, 0, 2.35f) - fw * 1.2f;
        cam->setViewMatrixAsLookAt(eye, eye + fw * 30.0f, osg::Vec3(0, 0, 1));
    }

    // ------------------------------------------------------------------ N8 player API
    // The first-person player (player.inc / boat_controller.inc) reads the ride pose and feeds the
    // helm input through these. Everything below is a thin accessor: the boat's physics, wake,
    // spray and engine state stay owned by this file.
    static bool ready() { return g_b.ready; }
    static float heading() { return g_b.heading; }
    static float speed() { return g_b.speed; }
    static float throttle() { return g_b.throttle; }
    static float steer() { return g_b.steer; }
    static float rpm() { return g_b.rpm; }
    static const osg::Vec3& positionRef() { return g_b.position; }
    static const osg::Quat& quaternion() { return g_b.quaternion; }
    static osg::Vec3 posLocal() { return toLocal(g_b.position); }
    static osg::Vec3 worldRef(const osg::Vec3& pBoatRef) { return worldOf(pBoatRef); }
    static float distToDock()
    {
        const float dx = g_b.position.x() - 64.5f, dz = g_b.position.z() - 36.5f;
        return std::sqrt(dx * dx + dz * dz);
    }
    static void toLocalWorld(const osg::Vec3& pRef, osg::Vec3& outLocal)
    {
        outLocal = toLocal(worldOf(pRef));
    }
    static osg::Vec3 localFromBoat(const osg::Vec3& pBoatRef)
    {
        return toLocal(worldOf(pBoatRef));
    }
    static osg::Vec3 boatFromLocal(const osg::Vec3& pLocal)
    {
        return g_b.quaternion.conj() * (toRef(pLocal) - g_b.position);
    }
    static void setPlayerControl(float thr, float st)
    {
        g_b.playerControl = true;
        g_b.playerThrottle = thr;
        g_b.playerSteer = st;
    }
    static void clearPlayerControl()
    {
        g_b.playerControl = false;
        g_b.playerThrottle = g_b.playerSteer = 0.0f;
    }
    static void beginDriving()
    {
        g_b.driven = true;
        g_b.moored = false;
    }
    static void stopDriving()
    {
        g_b.driven = false;
        g_b.throttle = 0.0f;
        g_b.throttleTarget = 0.0f;
        g_b.steer = 0.0f;
        clearPlayerControl();
    }
    static void moorHere()
    {
        g_b.moored = true;
        g_b.moorAnchor = g_b.position;
        g_b.moorHeading = g_b.heading;
    }
    // Bench boatHelm / boatFish pose (reference Bench.js:154-176): held on its mooring out in open
    // water at (30, 0, 150) ref, heading 0.6 rad. Moored + not driven, so the port's mooring spring
    // holds it at the bench pose for the whole capture instead of letting it drift on the swell.
    static void benchPose()
    {
        if (!g_b.ready) return;
        g_b.position.set(30.0f, 0.0f, 150.0f);
        g_b.quaternion = osg::Quat(0.6f, osg::Vec3(0, 1, 0));
        g_b.heading = 0.6f;
        g_b.moorAnchor = g_b.position;
        g_b.moorHeading = 0.6f;
        g_b.velocity.set(0, 0, 0);
        g_b.angular.set(0, 0, 0);
        g_b.throttle = g_b.throttleTarget = g_b.steer = g_b.rpm = 0.0f;
        g_b.driven = false;
        g_b.moored = true;
        clearPlayerControl();
        applyPose();
    }

    static void closeLog()
    {
        if (g_b.log) { std::fclose(g_b.log); g_b.log = 0; }
    }
} // namespace twBoat

#endif
