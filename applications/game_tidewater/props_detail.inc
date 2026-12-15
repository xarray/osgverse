// ---------------------------------------------------------------------------------------------
// The objects the title frame is made of: pier furniture, Joe's stall, the beach, the hut's porch.
//
// Everything here is ported from the reference's own emitters rather than eyeballed from the
// picture -- `src/world/Props.js` (barrel, crate, lobster trap, buoy, rope coil, net rack, bench,
// cleaning table, lamp post, lantern, bollard, cleat, tyre fender, life ring, rowboat), the
// per-object placements in `src/world/Pier.js`, `src/game/FishStand.js` + `src/game/StallKit.js`,
// and `src/world/Village.js` (`_beachProps`). Numbers in the comments are the reference's numbers.
//
// Frames: the reference is three.js, Y up. The scene is Z up with local x = -reference x, local
// y = reference z (twWorldX). Objects that the reference builds in their own object space (the
// stall, the boats) are built here in *that* space and converted by one of the two helpers below.
// ---------------------------------------------------------------------------------------------

#ifndef TW_PROPS_DETAIL_INC
#define TW_PROPS_DETAIL_INC

// Props.js C.* -- sRGB hex turned into linear. A few of them are lifted because this renderer's
// props are diffuse-only (no metalness term), so a linear 0x1d1c1b iron albedo renders as a
// silhouette; the reference's `hard` material is 0.4-0.95 metallic and gets its value from the
// specular lobe. Values here are the albedo that reproduces the reference's *rendered* value.
namespace twCol
{
    static const osg::Vec4 iron(0.100f, 0.098f, 0.095f, 1);
    static const osg::Vec4 galv(0.420f, 0.440f, 0.450f, 1);
    static const osg::Vec4 rubber(0.045f, 0.045f, 0.045f, 1);
    static const osg::Vec4 rope(0.420f, 0.330f, 0.180f, 1);
    static const osg::Vec4 ropeDark(0.200f, 0.145f, 0.070f, 1);
    static const osg::Vec4 ropeBlue(0.070f, 0.160f, 0.260f, 1);
    static const osg::Vec4 white(0.890f, 0.870f, 0.790f, 1);
    static const osg::Vec4 offwhite(0.760f, 0.745f, 0.700f, 1);
    static const osg::Vec4 orange(0.790f, 0.120f, 0.020f, 1);
    static const osg::Vec4 red(0.530f, 0.045f, 0.030f, 1);
    static const osg::Vec4 yellow(0.840f, 0.540f, 0.040f, 1);
    static const osg::Vec4 green(0.050f, 0.210f, 0.100f, 1);
    static const osg::Vec4 blue(0.030f, 0.150f, 0.360f, 1);
    static const osg::Vec4 black(0.014f, 0.014f, 0.014f, 1);
    static const osg::Vec4 glassWarm(0.500f, 0.360f, 0.150f, 1);
    static const osg::Vec4 netGreen(0.030f, 0.100f, 0.055f, 1);
    static const osg::Vec4 timber(0.430f, 0.375f, 0.300f, 1);   // weathered plank tone
    static const osg::Vec4 timberPale(0.560f, 0.510f, 0.430f, 1); // sun-bleached: rails, posts
    static const osg::Vec4 timberDark(0.230f, 0.185f, 0.130f, 1);
    static const osg::Vec4 teal(0.032f, 0.270f, 0.260f, 1);     // the pier sign's paint 0x2f8f8c
    static const osg::Vec4 coral(0.750f, 0.190f, 0.110f, 1);    // 0xe07a5f
}

// scene <- reference object space: (x, y, z)_ref(y up) -> (-x, z, y)_scene(z up). This is a proper
// rotation (determinant +1), so winding and normals survive it untouched.
static inline osg::Matrixd twSceneFromRefSpace()
{
    return osg::Matrixd(-1, 0, 0, 0,
                         0, 0, 1, 0,
                         0, 1, 0, 0,
                         0, 0, 0, 1);
}

// Point in a reference object frame -> scene-local coordinates.
static inline osg::Vec3 twRefToScene(const osg::Vec3& p)
{
    return osg::Vec3(-p.x(), p.z(), p.y());
}

namespace twProp
{
    using twCol::rope;
    using twCol::iron;

    // sagPoints(): a catenary-ish sag between two points, as a tapering rope hangs.
    static std::vector<osg::Vec3> sagPoints(const osg::Vec3& a, const osg::Vec3& b, float sag,
                                            int n)
    {
        std::vector<osg::Vec3> out;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float)i / (float)n;
            osg::Vec3 p = a + (b - a) * t;
            p.z() -= sag * std::sin(t * 3.14159265f);
            out.push_back(p);
        }
        return out;
    }

    // Props.js:957 buildBarrelProto -- staved barrel, 0.88 m, four iron hoops.
    static void barrel(PropBuilder& B, const osg::Vec3& c, float yaw, const osg::Vec4& tone)
    {
        std::vector<osg::Vec2> prof;
        for (int i = 0; i <= 6; ++i)
        {
            const float y = (float)i / 6.0f * 0.88f;
            prof.push_back(osg::Vec2(0.25f + 0.035f * std::sin(3.14159265f * y / 0.88f), y));
        }
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto at = [&](float x, float y, float z) {
            return c + osg::Vec3(x * cy - z * sy, x * sy + z * cy, y);
        };
        // vertical staves: the lathe is built in a local frame, so rotate the base point only and
        // use a yaw-rotated box for the hoops (they are rings, yaw does not change a ring)
        osg::Vec3 base = at(0, 0, 0);
        // painted/plain material path (mat 1): the timber path's 78-rad rings + 120/m fibre turn a
        // 0.5 m barrel into a banded drum at 15 m, which is not what the reference's scan looks like
        B.lathe(base, prof, 12, tone * 0.30f, 1.0f, false, true);
        for (int h = 0; h < 4; ++h)
        {
            const float y = (h == 0) ? 0.08f : (h == 1 ? 0.26f : (h == 2 ? 0.62f : 0.8f));
            const float r = 0.25f + 0.035f * std::sin(3.14159265f * y / 0.88f) + 0.004f;
            B.lathe(base + osg::Vec3(0, 0, y - 0.018f), { osg::Vec2(r, 0.0f), osg::Vec2(r, 0.035f) },
                    12, iron * 0.30f, 1.0f, false, false);
        }
        B.lathe(base + osg::Vec3(0, 0, 0.82f), { osg::Vec2(0.255f, 0.0f), osg::Vec2(0.255f, 0.025f) },
                12, tone * 0.34f, 1.0f, true, false);
    }

    // Props.js:978 buildCrateProto -- slatted wooden crate, 0.62 x 0.4 x 0.42.
    static void crate(PropBuilder& B, const osg::Vec3& c, float yaw, const osg::Vec4& tone)
    {
        const float w = 0.62f, d = 0.42f, h = 0.40f;
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto at = [&](float x, float y, float z) {
            return c + osg::Vec3(x * cy - z * sy, x * sy + z * cy, y);
        };
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                B.boxYaw(at(sx * (w * 0.5f - 0.02f), h * 0.5f, sz * (d * 0.5f - 0.02f)),
                         osg::Vec3(0.02f, h * 0.5f, 0.02f), yaw, tone * 0.85f, 0.0f);
        for (int i = 0; i < 3; ++i)
        {
            const float y = 0.07f + i * 0.13f;
            for (int sz = -1; sz <= 1; sz += 2)
                B.boxYaw(at(0, y, sz * (d * 0.5f - 0.005f)),
                         osg::Vec3((w - 0.02f) * 0.5f, 0.045f, 0.006f), yaw, tone * 1.05f, 0.0f);
            for (int sx = -1; sx <= 1; sx += 2)
                B.boxYaw(at(sx * (w * 0.5f - 0.005f), y, 0),
                         osg::Vec3(0.006f, 0.045f, (d - 0.02f) * 0.5f), yaw, tone * 0.95f, 0.0f);
        }
        B.boxYaw(at(0, 0.015f, 0), osg::Vec3((w - 0.03f) * 0.5f, 0.01f, (d - 0.03f) * 0.5f), yaw,
                 tone * 0.8f, 0.0f);
        for (int i = 0; i < 3; ++i)
            B.boxYaw(at(0, h - 0.01f, -d * 0.5f + 0.08f + i * 0.13f),
                     osg::Vec3(w * 0.5f, 0.009f, 0.045f), yaw, tone * 1.0f, 0.0f);
    }

    // Props.js:1001 buildTrapProto -- slat lobster pot, 0.9 long, 0.5 wide, half-round top.
    static void trap(PropBuilder& B, const osg::Vec3& c, float yaw, const osg::Vec4& tone)
    {
        const float L = 0.9f, W = 0.5f, R = 0.25f;
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto at = [&](float x, float y, float z) {
            return c + osg::Vec3(x * cy - z * sy, x * sy + z * cy, y);
        };
        for (int sz = -1; sz <= 1; sz += 2)
            B.boxYaw(at(0, 0.025f, sz * (W * 0.5f - 0.02f)), osg::Vec3(L * 0.5f, 0.025f, 0.025f),
                     yaw, tone * 0.62f, 1.0f);
        for (int i = 0; i < 5; ++i)
            B.boxYaw(at(0, 0.052f, -W * 0.5f + 0.06f + i * 0.095f),
                     osg::Vec3(L * 0.5f - 0.02f, 0.008f, 0.036f), yaw, tone * 0.62f, 1.0f);
        // half hoops over the top
        const float hx[3] = { -L * 0.5f + 0.03f, 0.0f, L * 0.5f - 0.03f };
        for (int k = 0; k < 3; ++k)
            B.ring(at(hx[k], 0.05f, 0), osg::Vec3(cy, sy, 0), R - 0.01f, 0.014f, 3, 8,
                   tone * 1.1f, 0.0f, 3.14159265f, false, 3.14159265f);
        // longitudinal slats around the arc
        for (int i = 0; i < 7; ++i)
        {
            const float a = ((float)i + 0.5f) / 7.0f * 3.14159265f;
            const float yy = 0.05f + std::sin(a) * (R - 0.005f);
            const float zz = std::cos(a) * (R - 0.005f);
            const osg::Vec3 pos = at(0, yy, zz);
            const osg::Vec3 ex(cy, sy, 0), ey(-sy, cy, 0);
            osg::Vec3 nrm = ey * std::cos(a) + osg::Vec3(0, 0, 1) * std::sin(a);
            B.quad(pos - ex * (L * 0.5f - 0.01f) - nrm * 0.008f,
                   pos + ex * (L * 0.5f - 0.01f) - nrm * 0.006f,
                   pos + ex * (L * 0.5f - 0.01f) + nrm * 0.006f,
                   pos - ex * (L * 0.5f - 0.01f) + nrm * 0.006f,
                   nrm, tone * 0.62f, 0, 0, L, 0.048f, 1.0f);
        }
        // net ends: a dark half disc at each end
        for (int e = 0; e < 2; ++e)
        {
            const float sx = e ? (L * 0.5f - 0.03f) : (-L * 0.5f + 0.03f);
            for (int i = 0; i < 10; ++i)
            {
                const float a0 = (float)i / 10.0f * 3.14159265f;
                const float a1 = (float)(i + 1) / 10.0f * 3.14159265f;
                const osg::Vec3 p0 = at(sx, 0.05f, 0);
                const osg::Vec3 p1 = at(sx, 0.05f + std::sin(a0) * (R - 0.01f), std::cos(a0) * (R - 0.01f));
                const osg::Vec3 p2 = at(sx, 0.05f + std::sin(a1) * (R - 0.01f), std::cos(a1) * (R - 0.01f));
                const osg::Vec3 nrm(cy * (e ? 1.0f : -1.0f), sy * (e ? 1.0f : -1.0f), 0);
                const int i0 = B.mesh.addVertex(p0, nrm, twCol::netGreen, osg::Vec3(0, 0, 0));
                const int i1 = B.mesh.addVertex(p1, nrm, twCol::netGreen, osg::Vec3(0, 0, 0));
                const int i2 = B.mesh.addVertex(p2, nrm, twCol::netGreen, osg::Vec3(0, 0, 0));
                if (e) B.mesh.addTriangle(i0, i1, i2); else B.mesh.addTriangle(i0, i2, i1);
            }
        }
    }

    // Props.js:434 buoy -- kind 0 egg float, 1 lobster spar, 2 round float. `a`/`b` are the two
    // paint colours; the reference switches at a fixed height on the lathe.
    static void buoy(PropBuilder& B, const osg::Vec3& c, float yaw, const osg::Vec4& a,
                     const osg::Vec4& b, int kind, float tilt = 0.0f)
    {
        // tilt: lean the float over (the loose ones on the sand lie down)
        const osg::Vec3 up = (std::fabs(tilt) < 1e-4f)
            ? osg::Vec3(0, 0, 1)
            : osg::Vec3(std::sin(tilt), 0, std::cos(tilt));
        const osg::Vec3 ax = osg::Vec3(std::cos(yaw), std::sin(yaw), 0);
        const osg::Vec3 az = ax ^ up;
        if (kind == 0)
        {
            const osg::Vec2 p[] = { osg::Vec2(0.0f, 0.0f), osg::Vec2(0.08f, 0.025f),
                                    osg::Vec2(0.125f, 0.12f), osg::Vec2(0.1f, 0.25f),
                                    osg::Vec2(0.04f, 0.305f), osg::Vec2(0.0f, 0.31f) };
            std::vector<osg::Vec2> prof(p, p + 6);
            // two-tone: split the profile at 0.15 m
            std::vector<osg::Vec2> lo, hi;
            for (size_t i = 0; i < prof.size(); ++i)
            {
                if (prof[i].y() <= 0.15f) lo.push_back(prof[i]);
                if (prof[i].y() >= 0.15f) hi.push_back(prof[i]);
            }
            if (lo.size() >= 2) B.lathe(c, lo, 8, b, 0.0f, false, false);
            if (hi.size() >= 2) B.lathe(c, hi, 8, a, 0.0f, false, false);
            B.ring(c + up * 0.335f, up, 0.025f, 0.008f, 3, 6, twCol::black, 0.0f);
        }
        else if (kind == 1)
        {
            const osg::Vec2 p[] = { osg::Vec2(0.0f, 0.0f), osg::Vec2(0.05f, 0.0f),
                                    osg::Vec2(0.09f, 0.08f), osg::Vec2(0.09f, 0.32f),
                                    osg::Vec2(0.05f, 0.4f), osg::Vec2(0.0f, 0.4f) };
            std::vector<osg::Vec2> prof(p, p + 6), lo, mid, hi;
            for (size_t i = 0; i < prof.size(); ++i)
            {
                if (prof[i].y() <= 0.14f) lo.push_back(prof[i]);
                if (prof[i].y() >= 0.14f && prof[i].y() <= 0.26f) mid.push_back(prof[i]);
                if (prof[i].y() >= 0.26f) hi.push_back(prof[i]);
            }
            if (lo.size() >= 2) B.lathe(c, lo, 8, a, 0.0f, false, false);
            if (mid.size() >= 2) B.lathe(c, mid, 8, b, 0.0f, false, false);
            if (hi.size() >= 2) B.lathe(c, hi, 8, a, 0.0f, true, false);
            B.cone(c, 0.012f, 0.014f, 0.5f, 5, twCol::timber, 0.0f, false);
        }
        else
        {
            const osg::Vec2 p[] = { osg::Vec2(0.0f, 0.0f), osg::Vec2(0.08f, 0.03f),
                                    osg::Vec2(0.09f, 0.12f), osg::Vec2(0.0f, 0.2f) };
            std::vector<osg::Vec2> prof(p, p + 4);
            B.lathe(c, prof, 7, a, 0.0f, false, false);
        }
        (void)az;
    }

    // Props.js:131 ropeCoil -- two layers of line on the deck.
    static void ropeCoil(PropBuilder& B, const osg::Vec3& c, float r0, float r1, int turns,
                         const osg::Vec4& tint)
    {
        std::vector<osg::Vec3> pts;
        const int n = turns * 12;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float)i / (float)n;
            const float a = t * turns * 6.2831853f;
            const float r = r0 + (r1 - r0) * t;
            pts.push_back(c + osg::Vec3(std::cos(a) * r, std::sin(a) * r, 0.02f + std::sin(a * 3.1f) * 0.004f));
        }
        pts.push_back(pts.back() + osg::Vec3(0.25f, 0.3f, 0.0f));
        B.tube(pts, 0.02f, 4, tint, 0.0f);
        std::vector<osg::Vec3> pts2;
        for (int i = 0; i <= 24; ++i)
        {
            const float a = (float)i / 24.0f * 12.5663706f + 1.3f;
            const float r = r0 + 0.05f + (r1 - r0 - 0.1f) * (float)i / 24.0f;
            pts2.push_back(c + osg::Vec3(std::cos(a) * r, std::sin(a) * r, 0.055f));
        }
        B.tube(pts2, 0.02f, 4, tint, 0.0f);
    }

    // Props.js:174 lifeRing -- orange/white ring with a rope around it.
    static void lifeRing(PropBuilder& B, const osg::Vec3& c, float yaw)
    {
        const osg::Vec3 axis(std::cos(yaw), std::sin(yaw), 0);
        // eight alternating segments, as the reference tints per angle
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 3; ++j)
            {
                const float a0 = (float)i / 8.0f * 6.2831853f;
                const float a1 = (float)(i + 1) / 8.0f * 6.2831853f;
                const osg::Vec4 col = (i % 2) ? twCol::white : twCol::orange;
                osg::Vec3 e1 = axis ^ osg::Vec3(0, 0, 1);
                if (e1.length() < 1e-4f) e1 = osg::Vec3(1, 0, 0);
                e1.normalize();
                osg::Vec3 e2 = axis ^ e1; e2.normalize();
                const float sub0 = a0 + (a1 - a0) * (float)j / 3.0f;
                const float sub1 = a0 + (a1 - a0) * (float)(j + 1) / 3.0f;
                const float b0 = 6.2831853f * 0.25f, b1 = 6.2831853f * 0.75f;
                const osg::Vec3 d0 = e1 * std::cos(sub0) + e2 * std::sin(sub0);
                const osg::Vec3 d1 = e1 * std::cos(sub1) + e2 * std::sin(sub1);
                const osg::Vec3 n0 = d0 * std::cos(b0) + axis * std::sin(b0);
                const osg::Vec3 n1 = d0 * std::cos(b1) + axis * std::sin(b1);
                const osg::Vec3 n2 = d1 * std::cos(b1) + axis * std::sin(b1);
                const osg::Vec3 n3 = d1 * std::cos(b0) + axis * std::sin(b0);
                B.quad(c + d0 * 0.29f + n0 * 0.06f, c + d0 * 0.29f + n1 * 0.06f,
                       c + d1 * 0.29f + n2 * 0.06f, c + d1 * 0.29f + n3 * 0.06f, n0, col,
                       0, 0, 0.3f, 0.1f, 0.0f);
            }
        B.ring(c, axis, 0.345f, 0.012f, 4, 16, twCol::white, 0.0f);
    }

    // Props.js:225 lampPost -- pale 0.14 m post, 3.2 m, iron arm and a hanging lantern.
    static void lantern(PropBuilder& B, const osg::Vec3& hook, float s)
    {
        B.ring(hook + osg::Vec3(0, 0, -0.02f * s), osg::Vec3(0, 0, 1), 0.02f * s, 0.005f * s, 3, 6,
               iron, 0.0f);
        // Props.js:225 lantern cap: B.cyl's rTop comes first in the reference, so the cap is a
        // pagoda that is WIDE at the bottom (y-0.13s, r 0.12) and narrow at the top (y-0.03s, r 0.02).
        // The port's cone had the radii swapped, which made an upward-opening funnel whose outer
        // faces pointed down at the lamp: the local light lit the whole cap cream at night (the
        // bright wedge above the arch lantern, ~rmse 135 at 0,1140). Restore the reference shape:
        // its outer normals face up and away from the light.
        B.cone(hook + osg::Vec3(0, 0, -0.13f * s), 0.12f * s, 0.02f * s, 0.1f * s, 6, iron, 0.0f);
        B.cone(hook + osg::Vec3(0, 0, -0.155f * s), 0.125f * s, 0.125f * s, 0.025f * s, 6, iron, 0.0f);
        const osg::Vec3 g = hook + osg::Vec3(0, 0, -0.355f * s);
        // material 3 = lantern glass (wood.frag): night-emissive warm glass as in the reference
        B.cone(g, 0.085f * s, 0.075f * s, 0.2f * s, 6, twCol::glassWarm, 3.0f, false);
        for (int i = 0; i < 4; ++i)
        {
            const float a = (float)i / 4.0f * 6.2831853f + 0.7853982f;
            B.beam(g + osg::Vec3(std::cos(a) * 0.085f * s, std::sin(a) * 0.085f * s, 0.0f),
                   g + osg::Vec3(std::cos(a) * 0.085f * s, std::sin(a) * 0.085f * s, 0.2f * s),
                   0.007f * s, 0.007f * s, iron, 0.0f);
        }
        B.cone(g + osg::Vec3(0, 0, -0.04f * s), 0.1f * s, 0.07f * s, 0.04f * s, 6, iron, 0.0f);
    }

    static osg::Vec3 lampPost(PropBuilder& B, const osg::Vec3& base, float armYaw, float h)
    {
        const osg::Vec4 pc = twCol::offwhite;
        B.box(base + osg::Vec3(0, 0, h * 0.5f), osg::Vec3(0.07f, 0.07f, h * 0.5f), pc, 1.0f);
        B.box(base + osg::Vec3(0, 0, h + 0.03f), osg::Vec3(0.09f, 0.09f, 0.03f), pc, 0.0f);
        const osg::Vec3 ax(std::cos(armYaw), std::sin(armYaw), 0);
        const float ay = h - 0.18f;
        // arm: 0.62 m out along +local z of the reference's frame, i.e. along ax here
        B.beam(base + ax * 0.04f + osg::Vec3(0, 0, ay), base + ax * 0.66f + osg::Vec3(0, 0, ay),
               0.035f, 0.035f, iron, 0.0f);
        B.beam(base + ax * 0.14f + osg::Vec3(0, 0, ay - 0.34f), base + ax * 0.40f + osg::Vec3(0, 0, ay),
               0.012f, 0.012f, iron, 0.0f);
        const osg::Vec3 hook = base + ax * 0.60f + osg::Vec3(0, 0, ay - 0.02f);
        lantern(B, hook, 1.0f);
        return hook + osg::Vec3(0, 0, -0.26f);
    }

    // Props.js:244 pathLight -- the low boardwalk / path light: 0.12 m timber post with a small
    // iron cap, a warm glass cylinder and a flared rain cap. Returns the lantern centre
    // (base + (0, 0, 1.24)); `base` is the reference's ground - 0.25 datum, so the post rises
    // 0.85 m out of the sand / deck and the glass sits at ground + 0.92..1.07 m.
    static osg::Vec3 pathLight(PropBuilder& B, const osg::Vec3& base, float seed)
    {
        // dark stained timber (the reference's path light post reads ~90,79,68 in the day frame,
        // i.e. a dark brown post; the pale twCol::timber rendered ~185,174,157)
        const osg::Vec4 wd = osg::Vec4(0.135f, 0.108f, 0.080f, 1) * (0.90f + 0.20f * seed);
        B.box(base + osg::Vec3(0, 0, 0.55f), osg::Vec3(0.06f, 0.06f, 0.55f), wd, 0.0f, 1);
        B.box(base + osg::Vec3(0, 0, 1.12f), osg::Vec3(0.08f, 0.08f, 0.02f), wd, 0.0f, 0);
        const osg::Vec3 gy = base + osg::Vec3(0, 0, 1.14f);
        B.cone(gy, 0.07f, 0.07f, 0.03f, 8, iron, 0.0f, true);
        // material 3 = lantern glass (wood.frag): warm emissive at night, pale glass by day
        B.cone(gy + osg::Vec3(0, 0, 0.03f), 0.06f, 0.06f, 0.15f, 8, twCol::glassWarm, 3.0f, false);
        B.cone(gy + osg::Vec3(0, 0, 0.18f), 0.015f, 0.1f, 0.07f, 8, iron, 0.0f, true);
        return base + osg::Vec3(0, 0, 1.24f);
    }

    // Props.js:262 bench.
    static void bench(PropBuilder& B, const osg::Vec3& c, float yaw, float len)
    {
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto at = [&](float x, float z) { return c + osg::Vec3(x * cy - z * sy, x * sy + z * cy, 0); };
        for (int i = 0; i < 3; ++i)
            B.boxYaw(at(0, -0.13f + i * 0.13f) + osg::Vec3(0, 0, 0.44f),
                     osg::Vec3(len * 0.5f, 0.055f, 0.02f), yaw, twCol::timber * 1.05f, 0.0f);
        for (int s = -1; s <= 1; s += 2)
        {
            const float sx = s * (len * 0.5f - 0.15f);
            B.boxYaw(at(sx, -0.13f) + osg::Vec3(0, 0, 0.21f), osg::Vec3(0.035f, 0.035f, 0.21f),
                     yaw, twCol::timber, 1.0f);
            B.boxYaw(at(sx, 0.13f) + osg::Vec3(0, 0, 0.21f), osg::Vec3(0.035f, 0.035f, 0.21f),
                     yaw, twCol::timber, 1.0f);
            B.boxYaw(at(sx, 0) + osg::Vec3(0, 0, 0.40f), osg::Vec3(0.03f, 0.2f, 0.025f),
                     yaw, twCol::timber, 2.0f);
            B.beam(at(sx, -0.2f) + osg::Vec3(0, 0, 0.42f), at(sx, -0.28f) + osg::Vec3(0, 0, 0.9f),
                   0.03f, 0.025f, twCol::timber, 0.0f);
        }
        B.boxYaw(at(0, -0.245f) + osg::Vec3(0, 0, 0.68f), osg::Vec3(len * 0.5f, 0.015f, 0.05f),
                 yaw, twCol::timber * 1.02f, 0.0f);
        B.boxYaw(at(0, -0.27f) + osg::Vec3(0, 0, 0.84f), osg::Vec3(len * 0.5f, 0.015f, 0.05f),
                 yaw, twCol::timber * 1.02f, 0.0f);
    }

    // Props.js:392 cleaningTable -- five-board top on four legs, a low shelf.
    static void cleaningTable(PropBuilder& B, const osg::Vec3& c, float yaw)
    {
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto at = [&](float x, float z) { return c + osg::Vec3(x * cy - z * sy, x * sy + z * cy, 0); };
        for (int i = 0; i < 5; ++i)
            B.boxYaw(at(0, -0.26f + i * 0.13f) + osg::Vec3(0, 0, 0.88f),
                     osg::Vec3(0.675f, 0.06f, 0.0225f), yaw, twCol::timber * 1.06f, 0.0f);
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                B.boxYaw(at(sx * 0.6f, sz * 0.27f) + osg::Vec3(0, 0, 0.43f),
                         osg::Vec3(0.035f, 0.035f, 0.43f), yaw, twCol::timber, 1.0f);
        B.boxYaw(at(0, 0) + osg::Vec3(0, 0, 0.25f), osg::Vec3(0.625f, 0.25f, 0.015f), yaw,
                 twCol::timber * 0.9f, 0.0f);
    }

    // Props.js:283 bucket -- a tapered pail with a galvanised handle.
    static void bucket(PropBuilder& B, const osg::Vec3& c, const osg::Vec4& tint)
    {
        const osg::Vec2 p[] = { osg::Vec2(0.0f, 0.0f), osg::Vec2(0.1f, 0.0f), osg::Vec2(0.135f, 0.28f),
                                osg::Vec2(0.13f, 0.29f), osg::Vec2(0.095f, 0.03f) };
        std::vector<osg::Vec2> prof(p, p + 5);
        B.lathe(c, prof, 12, tint, 0.0f, false, true);
        B.ring(c + osg::Vec3(0, 0, 0.29f), osg::Vec3(0, 1, 0), 0.14f, 0.006f, 3, 10, twCol::galv,
               0.0f, 3.14159265f);
    }

    // Props.js:92 bollard -- cast iron mooring bollard, 0.5 m.
    static void bollard(PropBuilder& B, const osg::Vec3& c)
    {
        const osg::Vec2 p[] = { osg::Vec2(0.0f, 0.0f), osg::Vec2(0.21f, 0.0f), osg::Vec2(0.21f, 0.045f),
                                osg::Vec2(0.14f, 0.075f), osg::Vec2(0.115f, 0.14f), osg::Vec2(0.11f, 0.3f),
                                osg::Vec2(0.125f, 0.37f), osg::Vec2(0.175f, 0.41f), osg::Vec2(0.18f, 0.45f),
                                osg::Vec2(0.14f, 0.49f), osg::Vec2(0.0f, 0.5f) };
        std::vector<osg::Vec2> prof(p, p + 11);
        B.lathe(c, prof, 14, iron * 1.2f, 0.0f, false, true);
        for (int i = 0; i < 4; ++i)
        {
            const float a = (float)i / 4.0f * 6.2831853f + 0.7853982f;
            B.cone(c + osg::Vec3(std::cos(a) * 0.17f, std::sin(a) * 0.17f, 0.045f), 0.018f, 0.022f,
                   0.025f, 6, iron, 0.0f);
        }
    }

    // Props.js:107 cleat.
    static void cleat(PropBuilder& B, const osg::Vec3& c, float yaw)
    {
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        B.boxYaw(c + osg::Vec3(0, 0, 0.012f), osg::Vec3(0.13f, 0.045f, 0.012f), yaw, iron, 0.0f);
        for (int s = -1; s <= 1; s += 2)
            B.boxYaw(c + osg::Vec3(0.065f * s * cy, 0.065f * s * sy, 0.055f),
                     osg::Vec3(0.025f, 0.0275f, 0.035f), yaw, iron, 0.0f);
        B.beam(c + osg::Vec3(0, 0, 0.1f) - osg::Vec3(cy, sy, 0) * 0.2f,
               c + osg::Vec3(0, 0, 0.1f) + osg::Vec3(cy, sy, 0) * 0.2f, 0.026f, 0.013f, iron, 0.0f);
    }

    // Props.js:121 tireFender -- a tyre hung against a vertical face by a rope.
    static void tireFender(PropBuilder& B, const osg::Vec3& c, float yTop, float drop, float faceYaw)
    {
        // the face normal points along faceYaw; the tyre's plane contains it
        const osg::Vec3 nrm(std::cos(faceYaw), std::sin(faceYaw), 0);
        const osg::Vec3 ctr = c + osg::Vec3(0, 0, yTop - drop);
        B.ring(ctr, nrm, 0.27f, 0.1f, 7, 14, twCol::rubber * 1.6f, 0.0f);
        B.tube(sagPoints(c + osg::Vec3(0, 0, yTop + 0.02f), ctr + osg::Vec3(0, 0, 0.33f), 0.02f, 4),
               0.016f, 4, twCol::rope, 0.0f);
    }

    // Props.js:702 netRack -- two posts, a head rope and a net panel hanging in it. The panel is a
    // sheet (the reference draws the whole net as one grid surface with the 'net' material), not a
    // lattice of rods: at the title frame's distances a wire lattice disappears and a dark sheet
    // reads as netting, which is what the reference's material ends up looking like too.
    static void netPanel(PropBuilder& B, const osg::Vec3& top0, const osg::Vec3& top1, float drop,
                         const osg::Vec4& tint, int cols, int rows, float planeYaw)
    {
        const osg::Vec3 axN(-std::sin(planeYaw), std::cos(planeYaw), 0);  // panel normal
        std::vector<std::vector<osg::Vec3> > P;
        for (int j = 0; j <= rows; ++j)
        {
            std::vector<osg::Vec3> row;
            const float v = (float)j / (float)rows;
            for (int i = 0; i <= cols; ++i)
            {
                const float u = (float)i / (float)cols;
                osg::Vec3 p = top0 + (top1 - top0) * (0.5f + (u - 0.5f) * (1.0f - v * 0.18f));
                p.z() -= v * drop + std::sin(u * 3.14159265f) * 0.06f * v;
                p += axN * (std::sin(v * 1.5707963f) * 0.03f + std::sin(u * 9.1f + v * 4.3f) * 0.012f);
                row.push_back(p);
            }
            P.push_back(row);
        }
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < cols; ++i)
            {
                osg::Vec3 n = ((P[j][i + 1] - P[j][i]) ^ (P[j + 1][i] - P[j][i]));
                if (n.length() < 1e-8f) continue;
                n.normalize();
                if (n * axN < 0.0f) n = -n;
                // a smooth, weak tone drift only: per-quad random values turned the sheet into a
                // green-and-white zigzag at 2 m
                // one uv for the whole panel: the timber path's rings/fibre are 78 and 120 rad per
                // *uv unit*, so per-cell uvs turned the sheet into a triangular camo pattern
                const float uu = (float)i / (float)cols, vv = (float)j / (float)rows;
                const float sh = 0.94f + 0.08f * std::sin(uu * 6.3f) * std::sin(vv * 4.1f + 1.3f);
                const osg::Vec4 col = tint * sh;
                // both faces, 4 mm apart: a single-sided sheet loses every quad whose winding the
                // cull test rejects, which is what produced a checkerboard of net and background
                for (int f = 1; f >= -1; f -= 2)
                {
                    const osg::Vec3 off = axN * (f * 0.004f);
                    const osg::Vec3 nn = axN * (float)f;
                    const osg::Vec3 tuv(0.05f, 0.05f, 5.0f);   // material 5 = netting (see wood.frag)
                    const int i0 = B.mesh.addVertex(P[j][i] + off, nn, col, tuv);
                    const int i1 = B.mesh.addVertex(P[j][i + 1] + off, nn, col, tuv);
                    const int i2 = B.mesh.addVertex(P[j + 1][i + 1] + off, nn, col, tuv);
                    const int i3 = B.mesh.addVertex(P[j + 1][i] + off, nn, col, tuv);
                    if (f > 0) B.mesh.addQuad(i0, i1, i2, i3); else B.mesh.addQuad(i0, i3, i2, i1);
                }
            }
        B.tube(P[0], 0.006f, 4, twCol::rope * 0.9f, 0.0f);
    }

    static void netRack(PropBuilder& B, const osg::Vec3& g, float yaw, float len,
                        const osg::Vec4& tint)
    {
        const osg::Vec3 ax(std::cos(yaw), std::sin(yaw), 0);
        for (int s = -1; s <= 1; s += 2)
        {
            const osg::Vec3 p = g + ax * (s * len * 0.5f);
            B.cone(p + osg::Vec3(0, 0, -0.4f), 0.06f, 0.07f, 2.4f, 6, twCol::timber * 0.95f, 0.0f);
        }
        const osg::Vec3 a = g + ax * (-len * 0.5f) + osg::Vec3(0, 0, 1.95f);
        const osg::Vec3 b = g + ax * (len * 0.5f) + osg::Vec3(0, 0, 1.95f);
        netPanel(B, a, b, 1.5f, tint, 12, 8, yaw + 1.5707963f);
    }

    // Props.js:511 rowboat -- lofted hull, origin at the keel midpoint, length along z, bow +z,
    // gunwale at D. upsideDown rests it on its gunwales.
    struct HullSection { float halfB, sheer, keel, z; };
    static HullSection hullSection(float t, float L, float Bm, float D)
    {
        HullSection S;
        const float f = (t < 0.42f) ? (0.7f + 0.3f * std::sin(1.5707963f * t / 0.42f))
                                    : std::pow(std::cos(1.5707963f * (t - 0.42f) / 0.58f), 0.85f);
        S.halfB = Bm * 0.5f * f;
        S.sheer = D + 0.09f * std::pow(2.0f * t - 1.0f, 2.0f) + 0.1f * t * t;
        S.keel = 0.05f * std::pow(std::max(0.0f, 0.45f - t) / 0.45f, 2.0f)
               + 0.42f * std::pow(std::max(0.0f, t - 0.62f) / 0.38f, 2.2f);
        S.z = (t - 0.5f) * L;
        return S;
    }

    static void rowboat(PropBuilder& B, const osg::Vec3& pos, float yaw, float L, float Bm, float D,
                        bool upside, const osg::Vec4& hull, const osg::Vec4& bottom)
    {
        const int NT = 16, NS = 10;
        // boat space (x across, y up, z along, bow +z) -> scene. The reference mirrors x on
        // upside-down (a roll of pi about the boat's long axis) and drops it by the gunwale depth.
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        auto pv = [&](const osg::Vec3& p) {
            osg::Vec3 q = upside ? osg::Vec3(-p.x(), -p.y() - (D + 0.035f), p.z())
                                 : p;
            const osg::Vec3 r(q.x() * cy + q.z() * sy, q.y(), -q.x() * sy + q.z() * cy);
            return pos + osg::Vec3(-r.x(), r.z(), r.y());
        };
        auto nv = [&](const osg::Vec3& n) {
            osg::Vec3 q = upside ? osg::Vec3(-n.x(), -n.y(), n.z()) : n;
            const osg::Vec3 r(q.x() * cy + q.z() * sy, q.y(), -q.x() * sy + q.z() * cy);
            return osg::Vec3(-r.x(), r.z(), r.y());
        };
        auto secPoint = [&](float t, float s, osg::Vec3& out) {
            const HullSection S = hullSection(t, L, Bm, D);
            const float a = std::fabs(s) * 1.5707963f;
            const float xx = S.halfB * (s < 0 ? -1.0f : 1.0f) * std::pow(std::sin(a), 0.85f);
            const float yy = S.keel + (S.sheer - S.keel) * (1.0f - std::pow(std::cos(a), 1.25f));
            out = osg::Vec3(xx, yy, S.z);
        };
        // grid of the outer hull; the normal is the section tangent crossed with the across tangent
        std::vector<osg::Vec3> P((NT + 1) * (NS + 1)), N((NT + 1) * (NS + 1));
        for (int i = 0; i <= NT; ++i)
            for (int j = 0; j <= NS; ++j)
            {
                const float t = 0.02f + 0.96f * (float)i / (float)NT;
                const float s = -1.0f + 2.0f * (float)j / (float)NS;
                osg::Vec3 p, pt, pt2, ps, ps2;
                secPoint(t, s, p);
                secPoint(std::min(1.0f, t + 1e-3f), s, pt);
                secPoint(std::max(0.0f, t - 1e-3f), s, pt2);
                secPoint(t, std::min(1.0f, s + 1e-3f), ps);
                secPoint(t, std::max(-1.0f, s - 1e-3f), ps2);
                osg::Vec3 dt = pt - pt2, ds = ps - ps2;
                osg::Vec3 n = dt ^ ds;
                if (n.length() < 1e-8f) n = osg::Vec3(0, -1, 0);
                n.normalize();
                const osg::Vec3 ctr(p.x(), p.y() - D * 0.9f, 0);
                if (n.x() * ctr.x() + n.y() * ctr.y() < 0.0f) n = -n;
                P[i * (NS + 1) + j] = p;
                N[i * (NS + 1) + j] = n;
            }
        const float waterline = D * 0.42f;
        for (int i = 0; i < NT; ++i)
            for (int j = 0; j < NS; ++j)
            {
                const int a = i * (NS + 1) + j, b = (i + 1) * (NS + 1) + j;
                const int c = (i + 1) * (NS + 1) + j + 1, d = i * (NS + 1) + j + 1;
                const float avgY = (P[a].y() + P[b].y() + P[c].y() + P[d].y()) * 0.25f;
                const osg::Vec4 col = (avgY < waterline) ? bottom : hull;
                const int i0 = B.mesh.addVertex(pv(P[a]), nv(N[a]), col, osg::Vec3(0, 0, 0));
                const int i1 = B.mesh.addVertex(pv(P[b]), nv(N[b]), col, osg::Vec3(1, 0, 0));
                const int i2 = B.mesh.addVertex(pv(P[c]), nv(N[c]), col, osg::Vec3(1, 1, 0));
                const int i3 = B.mesh.addVertex(pv(P[d]), nv(N[d]), col, osg::Vec3(0, 1, 0));
                if (upside) B.mesh.addQuad(i0, i3, i2, i1); else B.mesh.addQuad(i0, i1, i2, i3);
            }
        // the inside of the hull, so an upright boat does not read as a dark hole
        if (!upside)
        {
            const osg::Vec4 inner(0.62f, 0.58f, 0.50f, 1);
            std::vector<osg::Vec3> Q((NT + 1) * (NS + 1));
            for (int i = 0; i <= NT; ++i)
                for (int j = 0; j <= NS; ++j)
                    Q[i * (NS + 1) + j] = P[i * (NS + 1) + j] - N[i * (NS + 1) + j] * 0.03f;
            for (int i = 0; i < NT; ++i)
                for (int j = 0; j < NS; ++j)
                {
                    const int a = i * (NS + 1) + j, b = (i + 1) * (NS + 1) + j;
                    const int c = (i + 1) * (NS + 1) + j + 1, d = i * (NS + 1) + j + 1;
                    const osg::Vec3 nn = -(N[a] + N[b] + N[c] + N[d]) * 0.25f;
                    const int i0 = B.mesh.addVertex(pv(Q[a]), nv(nn), inner, osg::Vec3(0, 0, 0));
                    const int i1 = B.mesh.addVertex(pv(Q[b]), nv(nn), inner, osg::Vec3(1, 0, 0));
                    const int i2 = B.mesh.addVertex(pv(Q[c]), nv(nn), inner, osg::Vec3(1, 1, 0));
                    const int i3 = B.mesh.addVertex(pv(Q[d]), nv(nn), inner, osg::Vec3(0, 1, 0));
                    B.mesh.addQuad(i0, i3, i2, i1);
                }
        }
        // gunwales and keel as swept tubes
        for (int side = -1; side <= 1; side += 2)
        {
            std::vector<osg::Vec3> pts;
            for (int i = 0; i <= NT; ++i)
            {
                const float t = 0.02f + 0.96f * (float)i / (float)NT;
                osg::Vec3 p;
                secPoint(t, (float)side, p);
                p.x() -= side * 0.012f;
                p.y() += 0.01f;
                pts.push_back(pv(p));
            }
            B.tube(pts, 0.028f, 4, upside ? bottom : twCol::white, 0.0f);
        }
        std::vector<osg::Vec3> keel;
        for (int i = 0; i <= NT; ++i)
        {
            const float t = 0.02f + 0.96f * (float)i / (float)NT;
            osg::Vec3 p;
            secPoint(t, 0.0f, p);
            p.y() -= 0.015f;
            keel.push_back(pv(p));
        }
        B.tube(keel, 0.028f, 4, bottom, 0.0f);
        // transom
        const osg::Vec3 transomN = nv(osg::Vec3(0, 0, -1));
        for (int j = 0; j < NS; ++j)
        {
            osg::Vec3 p0, p1;
            secPoint(0.02f, -1.0f + 2.0f * (float)j / (float)NS, p0);
            secPoint(0.02f, -1.0f + 2.0f * (float)(j + 1) / (float)NS, p1);
            const osg::Vec3 ctr = pv(osg::Vec3(0, (p0.y() + p1.y()) * 0.5f, p0.z()));
            const int i0 = B.mesh.addVertex(ctr, transomN, hull, osg::Vec3(0, 0, 0));
            const int i1 = B.mesh.addVertex(pv(p0), transomN, hull, osg::Vec3(0, 0, 0));
            const int i2 = B.mesh.addVertex(pv(p1), transomN, hull, osg::Vec3(0, 0, 0));
            if (upside) B.mesh.addTriangle(i0, i2, i1); else B.mesh.addTriangle(i0, i1, i2);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Pier detail -- Pier.js, in scene coordinates. twPier::build() calls this after its deck and
// piles so everything still lands in one geometry (one draw call).
// ---------------------------------------------------------------------------------------------
namespace twPierDetail
{
    static const float X = twWorldX(55.0f);
    static const float DECK = 2.30f;
    static const float HALF_W = 1.30f;
    static const float Y0 = -64.0f;
    static const float Y1 = 40.0f;
    static const float HEAD_Y0 = 33.0f;
    static const float HEAD_HALF = 7.0f;
    static const float PILE_OFF = 1.47f;      // Pier.js PIER.pileOff = width/2 + 0.17
    static const float RAIL_TOP = DECK + 0.95f; // Pier.js:277 railTop = DK + 0.95

    // Pier.js:160-164 -- bents every 3.0 m from the landward end to the head's north cap row.
    static const std::vector<float>& bents()
    {
        static std::vector<float> z;
        if (!z.empty()) return z;
        const float zb0 = Y0 + 0.35f, zbN = HEAD_Y0 + 0.25f;
        const int nB = (int)((zbN - zb0) / 3.0f + 0.5f);
        for (int i = 0; i <= nB; ++i) z.push_back(zb0 + i * (zbN - zb0) / (float)nB);
        return z;
    }

    // Pier.js:166-167 -- bays where the rail has been lost to a storm.
    static bool railBay(int side, int i)
    {
        const std::vector<float>& bz = bents();
        const int last = (int)bz.size() - 1;
        if (i < 1 || i >= last) return false;
        static const int gapNeg[3] = { 9, 10, 20 };
        static const int gapPos[3] = { 14, 15, 26 };
        const int* gap = (side < 0) ? gapNeg : gapPos;
        for (int k = 0; k < 3; ++k) if (gap[k] == i) return false;
        return true;
    }

    // A head rail run (Pier.js:488-497): chunky top cap, mid rail, no extra posts (the head piles
    // already stand at the corners). `alongX` picks which way it runs.
    static void headRail(PropBuilder& B, float x0, float y0, float x1, float y1, float alongX)
    {
        const float len = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
        const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
        const osg::Vec4 tone(0.545f, 0.490f, 0.410f, 1);
        const osg::Vec3 half = alongX > 0.5f ? osg::Vec3(0.10f, len * 0.5f + 0.08f, 0.0225f)
                                            : osg::Vec3(len * 0.5f + 0.08f, 0.10f, 0.0225f);
        B.box(osg::Vec3(cx, cy, RAIL_TOP + 0.022f), half, tone, 0.0f);
        const osg::Vec3 halfM = alongX > 0.5f ? osg::Vec3(0.025f, len * 0.5f, 0.07f)
                                             : osg::Vec3(len * 0.5f, 0.025f, 0.07f);
        B.box(osg::Vec3(cx, cy, DECK + 0.48f), halfM, tone * 0.94f, 0.0f);
    }

    // The entrance arch and its painted fish sign (Pier.js:318-384), the walkway lamps
    // (Pier.js:306-316) and the T-head's outfitting (Pier.js:507-621).
    static void add(PropBuilder& B, std::mt19937& rng)
    {
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        auto tone = [&](float k) { return osg::Vec4(osg::Vec3(0.560f, 0.505f, 0.425f) * k, 1.0f); };
        const std::vector<float>& bz = bents();
        const int lastBent = (int)bz.size() - 1;

        // ---- walkway railings: top cap 0.2 m wide, mid rail, a post at every bent
        for (int bi = 0; bi < lastBent; ++bi)
        {
            for (int side = -1; side <= 1; side += 2)
            {
                if (!railBay(side, bi)) continue;
                const float za = bz[bi], zb = bz[bi + 1];
                const float px = X + side * PILE_OFF;
                const float len = zb - za;
                B.box(osg::Vec3(px, (za + zb) * 0.5f, RAIL_TOP + 0.022f),
                      osg::Vec3(0.10f, len * 0.5f + 0.08f, 0.0225f), tone(0.94f + 0.16f * u(rng)), 0.0f);
                const float mx = px - side * 0.06f;
                B.beam(osg::Vec3(mx, za - 0.05f, DECK + 0.48f), osg::Vec3(mx, zb + 0.05f, DECK + 0.48f),
                       0.025f, 0.07f, tone(0.88f + 0.14f * u(rng)), 0.0f);
            }
        }
        // every bent carries a pile on both faces (Pier.js:169-181); the ones that hold a rail
        // (or the arch) run up above the deck, the rest stop at the cap beam
        const float capTop = DECK - 0.055f - 0.22f - 0.26f;   // plankT + stringerH + capH
        for (size_t bi = 0; bi < bz.size(); ++bi)
        {
            for (int side = -1; side <= 1; side += 2)
            {
                const bool needPost = railBay(side, (int)bi) || railBay(side, (int)bi - 1)
                                   || bi == 0 || (int)bi == lastBent;
                float top = capTop;
                if (needPost) top = DECK + ((bi == 0) ? 2.75f + 0.25f : 0.95f);
                else if ((int)bi % 3 == 1) top = DECK + 0.45f;
                const float px = X + side * PILE_OFF;
                const float g = islandHeight(px, bz[bi]);
                const float r = (bi == 0) ? 0.17f : 0.145f;
                // mat 4 on the arch piles (bi == 0): wood.frag darkens that flat grey timber at
                // night. The reference's arch pile is weathered wood (dark albedo); the port's flat
                // 0.545 grey matched the sunlit day value (167 vs 168) but under the arch lantern it
                // read 177..229 against the reference's 86..135 at the bottom-left of night-village.
                B.cylinder(osg::Vec3(px, bz[bi], g - 1.2f), r, top - g + 1.2f, 8,
                           osg::Vec4(osg::Vec3(0.545f, 0.490f, 0.410f) * (0.9f + 0.2f * u(rng)), 1),
                           (bi == 0) ? 4.0f : 0.0f);
                if (needPost)
                    B.cylinder(osg::Vec3(px, bz[bi], top), r * 0.93f, 0.05f, 8, tone(0.95f), 0.0f);
            }
        }

        // ---- lamp posts along the walkway, arm over the deck (Pier.js:306-316)
        static const int lampBent[6] = { 3, 8, 13, 18, 23, 28 };
        static const int lampSide[6] = { -1, 1, -1, 1, -1, 1 };
        for (int i = 0; i < 6; ++i)
        {
            if (lampBent[i] >= lastBent) continue;
            const float lx = X + lampSide[i] * (HALF_W - 0.10f);
            const float lz = bz[lampBent[i]] + 0.32f;
            twProp::lampPost(B, osg::Vec3(lx, lz, DECK), -lampSide[i] * 1.5707963f, 3.1f);
        }

        // ---- entrance arch (Pier.js:318)
        {
            const float az = bz[0];
            const float by = DECK + 2.75f;
            const osg::Vec4 white = twCol::offwhite;
            B.box(osg::Vec3(X, az, by), osg::Vec3((2.6f + 1.1f) * 0.5f, 0.08f, 0.12f), white, 1.0f);
            B.box(osg::Vec3(X, az, by + 0.2f), osg::Vec3((2.6f + 1.35f) * 0.5f, 0.11f, 0.03f), white, 1.0f);
            for (int s = -1; s <= 1; s += 2)
                B.beam(osg::Vec3(X + s * (PILE_OFF - 0.12f), az, by - 0.62f),
                       osg::Vec3(X + s * (PILE_OFF - 0.62f), az, by - 0.10f),
                       0.05f, 0.045f, white, 0.0f);
            // the sign board: teal face, white rim, hung on two chains. The rim is four thin bars
            // around the board rather than a box behind it: a second box at the same centre put a
            // pale surface in front of the teal at the grazing angle the title camera sees it from.
            const float sy = by - 0.52f;
            B.box(osg::Vec3(X, az + 0.02f, sy), osg::Vec3(0.95f, 0.025f, 0.26f), twCol::teal, 1.0f);
            B.box(osg::Vec3(X, az + 0.02f, sy + 0.275f), osg::Vec3(0.99f, 0.018f, 0.015f), white, 1.0f);
            B.box(osg::Vec3(X, az + 0.02f, sy - 0.275f), osg::Vec3(0.99f, 0.018f, 0.015f), white, 1.0f);
            for (int s = -1; s <= 1; s += 2)
                B.box(osg::Vec3(X + s * 0.975f, az + 0.02f, sy), osg::Vec3(0.015f, 0.018f, 0.26f),
                      white, 1.0f);
            for (int s = -1; s <= 1; s += 2)
                B.beam(osg::Vec3(X + s * 0.7f, az + 0.02f, sy + 0.26f),
                       osg::Vec3(X + s * 0.7f, az + 0.02f, by - 0.12f), 0.008f, 0.008f, twCol::iron, 0.0f);
            // fish silhouette on both faces (Pier.js:341-358): an ellipse plus a forked tail
            for (int f = 1; f >= -1; f -= 2)
            {
                const float zf = az + 0.02f + f * 0.032f;
                const osg::Vec3 nrm(0, (float)f, 0);
                const osg::Vec4 col = twCol::coral;
                const int c = B.mesh.addVertex(osg::Vec3(X - 0.10f, zf, sy), nrm, col, osg::Vec3(0, 0, 1));
                for (int i = 0; i < 14; ++i)
                {
                    const float a0 = (float)i / 14.0f * 6.2831853f;
                    const float a1 = (float)(i + 1) / 14.0f * 6.2831853f;
                    const int i0 = B.mesh.addVertex(osg::Vec3(X - 0.10f + std::cos(a0) * 0.50f, zf,
                                                             sy + std::sin(a0) * 0.17f),
                                                    nrm, col, osg::Vec3(0, 0, 1));
                    const int i1 = B.mesh.addVertex(osg::Vec3(X - 0.10f + std::cos(a1) * 0.50f, zf,
                                                             sy + std::sin(a1) * 0.17f),
                                                    nrm, col, osg::Vec3(0, 0, 1));
                    if (f > 0) B.mesh.addTriangle(c, i0, i1);
                    else B.mesh.addTriangle(c, i1, i0);
                }
                // tail
                const osg::Vec3 t0(X + 0.36f, zf, sy), t1(X + 0.72f, zf, sy + 0.20f),
                              t2(X + 0.66f, zf, sy), t3(X + 0.72f, zf, sy - 0.20f);
                const int j0 = B.mesh.addVertex(t0, nrm, col, osg::Vec3(0, 0, 1));
                const int j1 = B.mesh.addVertex(t1, nrm, col, osg::Vec3(0, 0, 1));
                const int j2 = B.mesh.addVertex(t2, nrm, col, osg::Vec3(0, 0, 1));
                const int j3 = B.mesh.addVertex(t3, nrm, col, osg::Vec3(0, 0, 1));
                if (f > 0) { B.mesh.addTriangle(j0, j1, j2); B.mesh.addTriangle(j0, j2, j3); }
                else { B.mesh.addTriangle(j0, j2, j1); B.mesh.addTriangle(j0, j3, j2); }
                // eye
                B.cylinder(osg::Vec3(X - 0.42f, zf, sy + 0.04f), 0.035f, 0.008f, 8, twCol::black, 0.0f);
            }
            // a lantern hanging under each end of the beam (Pier.js:360): hangLantern's chain of
            // 0.1 m -> n = 3 links at 0.03 m pitch, so the lantern origin is hook.y - 0.09. The
            // port used to hang it straight from the hook, 0.09 m / ~25 px too high; the reference
            // glass sits at y 1182..1241 in the night village frame (chain links are the reference's
            // 0.012 m torus / 0.0032 m tube, alternating planes).
            for (int s = -1; s <= 1; s += 2)
            {
                const osg::Vec3 hook(X + s * (PILE_OFF + 0.30f), az - 0.07f, by - 0.12f);
                for (int k = 0; k < 3; ++k)
                    B.ring(hook + osg::Vec3(0, 0, -0.012f - k * 0.03f),
                           (k & 1) ? osg::Vec3(0, 1, 0) : osg::Vec3(1, 0, 0),
                           0.012f, 0.0032f, 3, 6, twCol::iron, 0.0f);
                twProp::lantern(B, hook + osg::Vec3(0, 0, -0.09f), 0.9f);
            }
        }

        // ---- T-head outfitting (Pier.js:507). 40 m of water and 60 m of pier away from the title
        // camera: these read as structure on the skyline, so they are the reference's shapes at the
        // reference's positions rather than studies.
        const float rowsZ[3] = { HEAD_Y0 + 0.25f, (HEAD_Y0 + Y1) * 0.5f, Y1 - 0.25f };
        const float hx0 = twWorldX(48.0f), hx1 = twWorldX(62.0f);
        const float edgeX = hx1;
        for (int i = 0; i < 2; ++i)
        {
            const float bzz = (i == 0) ? 34.3f : 38.7f;
            twProp::bollard(B, osg::Vec3(edgeX - 0.45f, bzz, DECK));
            twProp::ropeCoil(B, osg::Vec3(edgeX - 1.20f, bzz + (bzz < 36.0f ? 0.35f : -0.35f), DECK),
                             0.08f, 0.30f, 4, twCol::rope);
        }
        twProp::cleat(B, osg::Vec3(edgeX - 0.22f, 36.5f, DECK), 1.5707963f);
        for (int i = 0; i < 4; ++i)
        {
            const float fz[4] = { 33.75f, 36.0f, 37.35f, 39.25f };
            twProp::tireFender(B, osg::Vec3(edgeX, fz[i], 0), DECK - 0.04f, 0.75f, 0.0f);
        }
        twProp::bench(B, osg::Vec3(twWorldX(52.4f), 39.05f, DECK), 0.0f, 1.7f);
        twProp::lifeRing(B, osg::Vec3(twWorldX(55.8f), rowsZ[2] + 0.12f, DECK + 0.58f), 1.5707963f);
        twProp::cleaningTable(B, osg::Vec3(twWorldX(58.3f), 39.10f, DECK), 0.0f);
        twProp::bucket(B, osg::Vec3(twWorldX(59.3f), 39.25f, DECK), twCol::blue);
        // head lamps (Pier.js:614)
        twProp::lampPost(B, osg::Vec3(hx0 + 0.55f, 39.45f, DECK), 2.3561945f, 3.1f);
        twProp::lampPost(B, osg::Vec3(hx1 - 0.60f, 39.45f, DECK), -2.3561945f, 3.1f);

        // ---- deck clutter (Pier.js:588-644): crates, traps, barrels, rope
        struct Cluster { int kind; float x, z, yaw, y; };
        // kind 0 crate, 1 trap, 2 barrel
        const Cluster headClutter[] = {
            { 0, 49.25f, 34.35f, 0.05f, 0.0f }, { 0, 49.25f, 34.80f, -0.04f, 0.0f },
            { 0, 49.95f, 34.55f, 1.57f, 0.0f }, { 0, 49.30f, 34.55f, 0.20f, 0.40f },
            { 1, 50.10f, 38.55f, 0.02f, 0.0f }, { 1, 50.10f, 39.10f, -0.03f, 0.0f },
            { 1, 51.05f, 38.60f, 0.05f, 0.0f }, { 1, 50.30f, 38.80f, 0.12f, 0.31f },
            { 1, 50.50f, 38.75f, 1.20f, 0.31f },
            { 2, 48.75f, 36.10f, 0.30f, 0.0f }, { 2, 49.40f, 36.75f, 1.10f, 0.0f },
            { 0, twWorldX(55.95f), -3.10f, 1.40f, 0.0f }, { 0, twWorldX(55.95f), -3.05f, 1.20f, 0.40f },
            { 1, twWorldX(54.20f), 30.40f, 0.05f, 0.0f },
            { 0, twWorldX(54.05f), -40.20f, 0.10f, 0.0f },
        };
        const int nHead = (int)(sizeof(headClutter) / sizeof(headClutter[0]));
        for (int i = 0; i < nHead; ++i)
        {
            const Cluster& c = headClutter[i];
            const osg::Vec3 p(twWorldX(c.x), c.z, DECK + c.y);
            const osg::Vec4 tn(0.84f + 0.24f * u(rng), 0.82f + 0.20f * u(rng), 0.80f + 0.18f * u(rng), 1);
            if (c.kind == 0) twProp::crate(B, p, c.yaw, twCol::timber * tn.x());
            else if (c.kind == 1) twProp::trap(B, p, c.yaw, twCol::timber * tn.x());
            else twProp::barrel(B, p, c.yaw, tn);
        }
        // gear along the walkway (Pier.js:623-644)
        twProp::bucket(B, osg::Vec3(X + 0.90f, -21.30f, DECK), twCol::white);
        twProp::bucket(B, osg::Vec3(X - 0.95f, 12.60f, DECK), twCol::orange);
        twProp::ropeCoil(B, osg::Vec3(X + 0.85f, -33.00f, DECK), 0.07f, 0.24f, 3, twCol::ropeDark);
        twProp::ropeCoil(B, osg::Vec3(X - 0.85f, 21.50f, DECK), 0.06f, 0.22f, 4, twCol::rope);
        twProp::ropeCoil(B, osg::Vec3(X - 0.80f, 4.50f, DECK), 0.07f, 0.26f, 4, twCol::ropeBlue);
    }
}

#endif
