// ---------------------------------------------------------------------------------------------
// Joe's fish stall (FishStand.js:212 buildStallKit + StallKit.js), the beach props
// (Village.js:269 _beachProps) and the photoscanned props (props.bin).
//
// Object frames: the stall is built in its own frame (x across, y toward the counter, z up) and
// placed by the caller, exactly like the reference builds it in local space and puts a Group at
// STAND. The beach props are placed straight into the scene frame; the reference's (x, z) with the
// scene's x = twWorldX(reference x), y = reference z.
// ---------------------------------------------------------------------------------------------

#ifndef TW_PROPS_SCENE_INC
#define TW_PROPS_SCENE_INC

// Append `src` into `dst` with a transform applied to positions and normals. Used to place a block
// that was built in its own object frame (the stall's painted panels) into the world geometry.
static void appendTransformed(MeshBuilder& dst, const MeshBuilder& src, const osg::Matrixd& m)
{
    const int base = (int)dst.vertices->size();
    // rotations and translations only: the inverse is the correct normal transform for row vectors
    const osg::Matrixd ninv = osg::Matrixd::inverse(m);
    for (size_t i = 0; i < src.vertices->size(); ++i)
    {
        const osg::Vec3 p = (*src.vertices)[i];
        osg::Vec3 q = p * m;
        const osg::Vec3& sn = (*src.normals)[i];
        osg::Vec4 n4(sn.x(), sn.y(), sn.z(), 0.0f);
        n4 = n4 * ninv;
        osg::Vec3 n(n4.x(), n4.y(), n4.z());
        if (n.length() > 1e-6f) n.normalize();
        dst.addVertex(q, n, (*src.colors)[i], (*src.texcoords)[i]);
    }
    const osg::DrawElementsUInt* idx = src.indices.get();
    for (unsigned i = 0; i < idx->size(); ++i) dst.indices->push_back(base + (*idx)[i]);
}

namespace twStall
{
    static const float X = 49.9f, Z = -74.6f, YAW = 1.45f;   // FishStand.js:15 STAND
    static const float FLOOR = 0.06f;                         // STALL_FLOOR
    static const float ICE_TOP = 1.27f;                       // ICE_TOP
    // StallKit.js:35 ATLAS rectangles [u0, v0, u1, v1] with v running down the image
    static const float ATLAS_JOE[4] = { 0.0f, 0.0f, 1.0f, 0.25f };
    static const float ATLAS_PRICES[4] = { 0.0f, 0.5f, 0.5f, 1.0f };
    static const float ATLAS_DIAL[4] = { 0.75f, 0.5f, 1.0f, 1.0f };

    static float groundZ()
    {
        static float z = islandHeight(twWorldX(X), Z);
        return z;
    }

    // stall object space -> scene. The reference yaw is *not* negated here: the scene's
    // (x,y,z) = (-refX, refZ, refY) mapping is a rotation (det +1), so a rotation about the
    // reference's Y becomes the same-angle rotation about the scene's Z. (placeGeom() negates the
    // yaw because the hut geometry was authored with x mirrored; the stall is the one object in the
    // frame with a yaw near 90 degrees, and negating it turned the counter away from the camera.)
    static osg::Matrixd matrix()
    {
        return osg::Matrixd::rotate(YAW, osg::Vec3d(0, 0, 1))
             * osg::Matrixd::translate(twWorldX(X), Z, groundZ());
    }

    static osg::Vec3 toScene(const osg::Vec3& p) { return p * matrix(); }
    static float toSceneYaw(float yaw) { return yaw + YAW; }

    // ---------------------------------------------------------------- the stall body
    static void add(PropBuilder& B, std::mt19937& rng)
    {
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        // The reference's StallKit body is dark weathered timber; the port's first pass used a
        // light tan (0.40,0.33,0.245) which, in the stall's shade, came out ~2x too bright and
        // read as a single flat board next to the reference's dark planked counter. The base is
        // darkened to the shade value the 2560 reference shows (counter front ~0.13 sRGB) and the
        // walls are built from horizontal boards over a dark backing below, so the seams show.
        auto plank = [&](float k) { return osg::Vec4(osg::Vec3(0.232f, 0.188f, 0.140f) * k, 1.0f); };
        // The reference's StallKit uses the dark weathered Poly-Haven boards:
        //   WALL (s_weathered_brown_planks, mean sRGB ~96,75,57 = linear ~0.11,0.07,0.04) on the
        //   back wall / side walls / counter front; DECK (s_weathered_planks, ~80,67,59 = 0.08) on
        //   the posts, battens and counter top. The port's flat plank() base is ~2x brighter in
        //   linear than those textures, which is why the shaded back wall read 108,95,79 against
        //   the reference's 54,47,44 while the sunlit side wall matched. `wall`/`deck` scale the
        //   same tint to the reference's albedo means; wood.frag adds the grain/knots for twStall.
        auto deckK = [&](float k) { return plank(k * 0.42f); };
        const float hw = 1.3f;

        // floor, posts (a little out of true), eave beams
        B.box(osg::Vec3(0, -0.02f, FLOOR - 0.02f), osg::Vec3(1.3f, 0.81f, 0.02f), plank(0.90f), 0.0f);
        const float posts[4][3] = { { -1.25f, 0.75f, 2.45f }, { 1.25f, 0.75f, 2.42f },
                                    { -1.25f, -0.75f, 2.12f }, { 1.25f, -0.75f, 2.15f } };
        for (int i = 0; i < 4; ++i)
            B.boxYaw(osg::Vec3(posts[i][0], posts[i][1], posts[i][2] * 0.5f),
                     osg::Vec3(0.05f, 0.05f, posts[i][2] * 0.5f), 0.02f * (u(rng) - 0.5f),
                     plank(0.95f * 0.42f), 1.0f);
        B.box(osg::Vec3(0, 0.80f, 2.36f), osg::Vec3(1.36f, 0.035f, 0.06f), plank(0.46f), 0.0f);
        B.box(osg::Vec3(0, -0.80f, 2.06f), osg::Vec3(1.36f, 0.035f, 0.05f), plank(0.46f), 0.0f);
        // ---- wall boards: horizontal planks over a dark backing so the seams read as shadowed
        // gaps at 5 m (the reference's kit is textured planks; the flat slab read as one grey board).
        // `outward` picks which face the boards sit proud of (+1 = +y / +x side).
        auto boardsY = [&](float y, float halfT, float x0, float x1, float z0, float z1, int n,
                           float base, float outward, float scale, float mat)
        {
            const float xc = (x0 + x1) * 0.5f, hx = (x1 - x0) * 0.5f;
            const float zc = (z0 + z1) * 0.5f, hz = (z1 - z0) * 0.5f, bh = (z1 - z0) / n;
            B.box(osg::Vec3(xc, y - outward * halfT * 0.35f, zc), osg::Vec3(hx, halfT * 0.45f, hz),
                  osg::Vec4(0.070f, 0.054f, 0.038f, 1), mat);
            for (int i = 0; i < n; ++i)
            {
                const float z = z0 + (i + 0.5f) * bh;
                const float k = base * (0.86f + 0.26f * (0.5f + 0.5f * std::sin(i * 2.31f + base * 11.7f + y * 9.1f)));
                B.box(osg::Vec3(xc, y + outward * halfT * 0.55f, z),
                      osg::Vec3(hx, halfT * 0.55f, bh * 0.5f - 0.007f), plank(k * scale), mat);
            }
        };
        auto boardsX = [&](float x, float halfT, float y0, float y1, float z0, float z1, int n,
                           float base, float outward, float scale, float mat)
        {
            const float yc = (y0 + y1) * 0.5f, hy = (y1 - y0) * 0.5f;
            const float zc = (z0 + z1) * 0.5f, hz = (z1 - z0) * 0.5f, bh = (z1 - z0) / n;
            B.box(osg::Vec3(x - outward * halfT * 0.35f, yc, zc), osg::Vec3(halfT * 0.45f, hy, hz),
                  osg::Vec4(0.070f, 0.054f, 0.038f, 1), mat);
            for (int i = 0; i < n; ++i)
            {
                const float z = z0 + (i + 0.5f) * bh;
                const float k = base * (0.86f + 0.26f * (0.5f + 0.5f * std::sin(i * 2.31f + base * 11.7f + x * 9.1f)));
                B.box(osg::Vec3(x + outward * halfT * 0.55f, yc, z),
                      osg::Vec3(halfT * 0.55f, hy, bh * 0.5f - 0.007f), plank(k * scale), mat);
            }
        };
        // back wall (boards face the interior), side walls (boards face out), counter front. The
        // counter front takes the least direct light and sits over its own shaded ground, so it is
        // darker than the side walls (the reference's front reads ~0.13 sRGB, its left side ~0.40).
        // Wave 14: plank counts raised to the reference WALL/DECK board scale (its planked wall
        // reads ~12-14 rows over the 2.05 m back wall; the port's 8 boards / 25 cm read as big
        // slats against the reference's dense weathered planks). Back 15, sides 8, counter 8.
        // Wave 15: the back wall is split at x = -0.10 into the lantern-lit left panel (mat 6,
        // wood.frag lifts its night local-light response) and the dark inner right panel (mat 0).
        // Same board rows on both sides (same z range / count); the split only tags the material.
        boardsY(-0.815f, 0.015f, -hw, -0.10f, 0.04f, 2.06f, 15, 0.84f, 1.0f, 0.50f, 0.0f);
        boardsY(-0.815f, 0.015f, -0.10f, hw, 0.04f, 2.06f, 15, 0.84f, 1.0f, 0.50f, 6.0f);
        for (int s = -1; s <= 1; s += 2)
            boardsX(s * 1.30f, 0.015f, -0.775f, 0.775f, 0.04f, 1.06f, 8, 0.90f, (float)s, 0.50f,
                    s > 0 ? 6.0f : 0.0f);
        // Wave 16: mat 8 = the counter front; wood.frag shadows it under the overhang at night only.
        boardsY(0.815f, 0.015f, -hw, hw, 0.04f, 1.02f, 8, 0.72f, 1.0f, 0.50f, 8.0f);
        for (int s = -1; s <= 1; s += 2)
            B.box(osg::Vec3(s * 1.24f, 0.84f, 0.53f), osg::Vec3(0.04f, 0.015f, 0.49f),
                  plank(0.78f * 0.42f), 1.0f);
        // counter top and the shelf behind it
        // mat 7 = counter top / rear shelf / fish box: wood.frag dims these at night only.
        B.box(osg::Vec3(0, 0.86f, 1.02f), osg::Vec3(1.36f, 0.28f, 0.025f), deckK(1.02f), 7.0f);
        B.box(osg::Vec3(0, -0.63f, 0.70f), osg::Vec3(1.25f, 0.15f, 0.0175f), deckK(0.84f), 7.0f);
        for (int i = -1; i <= 1; ++i)
            B.box(osg::Vec3(i * 1.1f, -0.66f, 0.60f), osg::Vec3(0.015f, 0.13f, 0.09f), plank(0.8f), 1.0f);

        // roof: rafters and three corrugated sheets, sloping back (FishStand.js:244-250). The
        // reference rolls each sheet about x by -0.16 rad; the slab is built from its four
        // pitched corners so the underside reads too.
        // rooftop iron: the reference's is dark rust, and the stall sits inside the title frame's
        // sky_horizon sample window -- a pale roof there is visible as a band of lifted luminance
        for (int i = -1; i <= 1; ++i)
            B.box(osg::Vec3(i * 1.25f, 0, 2.33f), osg::Vec3(0.035f, 1.0f, 0.045f), plank(0.42f), 0.0f);
        const float pitch = -0.16f;
        for (int i = 0; i < 3; ++i)
        {
            const float x = -0.9f + i * 0.9f;
            const float z0 = 2.405f + i * 0.006f + (i == 2 ? 0.02f : 0.0f);
            const float hwid = 0.49f, dhalf = 1.06f;
            auto roofCorner = [&](float sx, float sy) {
                const float yy = sy * dhalf;
                return osg::Vec3(x + sx * hwid, yy, z0 + std::tan(pitch) * yy);
            };
            // Weathered corrugated iron, not solid rust: the reference's stall roof reads as
            // gray-blue tin with rust streaks and a rusty front sheet, and the port's orange
            // sheet (0.115,0.055,0.032) dominated the top of the stall in the village view.
            // roof tone: -18% / the right sheet -28%: the port's sheets read 104,89,70 and 99,92,77
            // against the reference's 92,81,66 and 79,71,60.
            const osg::Vec4 tin = (i == 2) ? osg::Vec4(0.112f, 0.086f, 0.071f, 1)
                                           : osg::Vec4(0.132f, 0.126f, 0.120f, 1);
            B.quadSlab(roofCorner(-1, -1), roofCorner(1, -1), roofCorner(1, 1), roofCorner(-1, 1),
                       0.012f, tin, 2.0f, hwid * 2.0f, dhalf * 2.0f);
        }

        // ---- the fish box of crushed ice on the counter (FishStand.js:257-272)
        // Wave 14: the reference's fish box is DECK layer (weathered planks, mean sRGB ~80,67,59),
        // not a raw planks; the port's plank() box read 120,100,73 at 21 h against the reference's
        // dark box (20..56), the biggest remaining Joe-stall error. deckK = the same DECK albedo
        // the counter top uses. The ice bed is dimmed too: the reference's crushed ice has small
        // bright fish/chunk peaks (p90 86) over a dark box, the port's whole bed read ~95-158.
        const float bx = 0.55f, bz = 0.86f, b0 = 1.045f, bh = 0.25f, bw = 0.98f, bd = 0.54f, t = 0.025f;
        B.box(osg::Vec3(bx, bz, b0 + 0.0125f), osg::Vec3(bw * 0.5f, bd * 0.5f, 0.0125f), deckK(0.95f), 7.0f);
        for (int s = -1; s <= 1; s += 2)
        {
            B.box(osg::Vec3(bx, bz + s * (bd * 0.5f - t * 0.5f), b0 + bh * 0.5f),
                  osg::Vec3(bw * 0.5f, t * 0.5f, bh * 0.5f), deckK(0.92f), 7.0f);
            B.box(osg::Vec3(bx + s * (bw * 0.5f - t * 0.5f), bz, b0 + bh * 0.5f),
                  osg::Vec3(t * 0.5f, bd * 0.5f - t, bh * 0.5f), deckK(0.92f), 7.0f);
        }
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                B.box(osg::Vec3(bx + sx * (bw * 0.5f - 0.012f), bz + sz * (bd * 0.5f - 0.012f),
                                b0 + bh * 0.5f),
                      osg::Vec3(0.025f, 0.025f, (bh - 0.02f) * 0.5f),
                      osg::Vec4(0.33f, 0.35f, 0.34f, 1), 7.0f);
        // the ice itself: a lumpy white bed, plus a blue-grey rim
        {
            const float iw = bw - 2 * t - 0.01f, id = bd - 2 * t - 0.01f;
            const int nx = 6, nz = 4;
            std::vector<osg::Vec3> P((nx + 1) * (nz + 1));
            for (int i = 0; i <= nx; ++i)
                for (int j = 0; j <= nz; ++j)
                {
                    const float x = bx - iw * 0.5f + iw * i / nx, y = bz - id * 0.5f + id * j / nz;
                    const float lump = 0.02f * std::sin(i * 2.3f) * std::sin(j * 1.7f);
                    P[i * (nz + 1) + j] = osg::Vec3(x, y, ICE_TOP + lump);
                }
            for (int i = 0; i < nx; ++i)
                for (int j = 0; j < nz; ++j)
                {
                    const osg::Vec3 n = osg::Vec3(0, 0, 1);
                    const osg::Vec4 col(0.36f, 0.41f, 0.44f, 1);
                    const int i0 = B.mesh.addVertex(P[i * (nz + 1) + j], n, col, osg::Vec3(0, 0, 7));
                    const int i1 = B.mesh.addVertex(P[(i + 1) * (nz + 1) + j], n, col, osg::Vec3(1, 0, 7));
                    const int i2 = B.mesh.addVertex(P[(i + 1) * (nz + 1) + j + 1], n, col, osg::Vec3(1, 1, 7));
                    const int i3 = B.mesh.addVertex(P[i * (nz + 1) + j + 1], n, col, osg::Vec3(0, 1, 7));
                    B.mesh.addQuad(i0, i1, i2, i3);
                }
        }

        // ---- hanging spring scale (FishStand.js:279-294)
        {
            const float sx0 = -0.62f, sz0 = 0.84f;
            B.cone(osg::Vec3(sx0, sz0, 1.56f), 0.004f, 0.004f, 0.5f, 5, osg::Vec4(0.4f, 0.4f, 0.39f, 1), 0.0f, false);
            B.ring(osg::Vec3(sx0, sz0, 1.82f), osg::Vec3(1, 0, 0), 0.018f, 0.004f, 4, 10, twCol::iron, 0.0f);
            B.cone(osg::Vec3(sx0, sz0, 1.68f), 0.1f, 0.1f, 0.05f, 16, osg::Vec4(0.30f, 0.035f, 0.02f, 1), 0.0f);
            B.ring(osg::Vec3(sx0, sz0 + 0.026f, 1.70f), osg::Vec3(0, 1, 0), 0.093f, 0.009f, 6, 20,
                   osg::Vec4(0.38f, 0.37f, 0.34f, 1), 0.0f);
            B.cone(osg::Vec3(sx0, sz0, 1.55f), 0.003f, 0.003f, 0.1f, 5, osg::Vec4(0.4f, 0.4f, 0.39f, 1), 0.0f, false);
            const osg::Vec2 pan[] = { osg::Vec2(0.0f, 0.0f), osg::Vec2(0.12f, 0.008f),
                                      osg::Vec2(0.15f, 0.035f), osg::Vec2(0.155f, 0.04f) };
            std::vector<osg::Vec2> pp(pan, pan + 4);
            B.lathe(osg::Vec3(sx0, sz0, 1.39f), pp, 18, osg::Vec4(0.5f, 0.5f, 0.48f, 1), 0.0f, true, false);
        }

        // ---- floats tied in a bunch on the left post (FishStand.js:296-304)
        {
            // sun-faded paint (StallKit's float layer chalks the colour out): the reference's floats
            // are pale salmon / cream / dull yellow, not saturated
            const osg::Vec4 cols[4] = { osg::Vec4(0.40f, 0.11f, 0.06f, 1), twCol::offwhite * 0.85f,
                                        osg::Vec4(0.44f, 0.30f, 0.10f, 1), osg::Vec4(0.40f, 0.11f, 0.06f, 1) };
            for (int i = 0; i < 4; ++i)
            {
                const osg::Vec3 p(1.36f + (i % 2) * 0.07f, 0.82f + (i % 2) * 0.05f, 1.95f - i * 0.2f);
                // a trawl float: 0.19 m barrel with rounded ends (FishStand.js:347-360)
                std::vector<osg::Vec2> prof;
                for (int k = 0; k <= 10; ++k)
                {
                    const float tt = (float)k / 10.0f;
                    const float e = std::min(tt, 1.0f - tt) / 0.25f;
                    const float ee = std::min(1.0f, e);
                    prof.push_back(osg::Vec2(0.014f + 0.05f * std::sqrt(ee * (2.0f - ee)),
                                             (tt - 0.5f) * 0.19f));
                }
                B.lathe(p, prof, 12, cols[i], 0.0f, false, false);
                std::vector<osg::Vec3> rope;
                rope.push_back(osg::Vec3(1.31f, 0.80f, 2.25f - i * 0.05f));
                rope.push_back(p + osg::Vec3(0, 0, 0.11f));
                B.tube(rope, 0.005f, 3, twCol::rope * 0.9f, 0.0f);
            }
        }
        // a coil of line on the floor and the lantern's rope
        twProp::ropeCoil(B, osg::Vec3(0.95f, -0.5f, FLOOR), 0.2f, 0.22f, 5, osg::Vec4(0.30f, 0.24f, 0.13f, 1));
        {
            std::vector<osg::Vec3> lr;
            lr.push_back(osg::Vec3(0.9f, 0.1f, 2.32f));
            lr.push_back(osg::Vec3(0.9f, 0.1f, 2.16f));
            B.tube(lr, 0.004f, 3, twCol::iron, 0.0f);
        }

        // ---- an old net drying over the outside of the left wall (FishStand.js:384-413)
        twProp::netPanel(B, osg::Vec3(1.335f, -0.68f + 0.62f, 1.08f),
                         osg::Vec3(1.335f, -0.68f - 0.62f, 1.08f), 0.8f, osg::Vec4(0.22f, 0.24f, 0.15f, 1),
                         14, 10, 3.14159265f);
        for (int k = 0; k < 3; ++k)
        {
            const float zz = -0.68f + 0.62f - (0.25f + k * 0.30f);
            twProp::buoy(B, osg::Vec3(1.365f, zz, 1.06f), 0.0f, osg::Vec4(0.62f, 0.60f, 0.54f, 1),
                         osg::Vec4(0.62f, 0.60f, 0.54f, 1), 2);
        }
    }

    // ---------------------------------------------------------------- painted panels
    // The sign board, the A-frame chalkboard and the scale's dial face. These are the only parts of
    // the stall that need the reference's signs.png, so they go into the scan geometry with the
    // atlas shader: texcoord.z picks the composite (1 sign, 2 chalk, 3 dial). Built in the stall's
    // own frame and then placed, like the rest of the stall.
    static void addSigns(MeshBuilder& mb)
    {
        MeshBuilder tmp;
        // hand-painted sign on the front eave: 2.3 x 0.32 m at (0, 0.855, 2.13) facing +y
        {
            const osg::Vec3 c(0, 0.855f, 2.13f);
            const float hx = 1.15f, hz = 0.16f;
            const osg::Vec3 p0 = c + osg::Vec3(-hx, 0, -hz), p1 = c + osg::Vec3(hx, 0, -hz);
            const osg::Vec3 p2 = c + osg::Vec3(hx, 0, hz), p3 = c + osg::Vec3(-hx, 0, hz);
            const float u0 = ATLAS_JOE[0], v0 = ATLAS_JOE[1], u1 = ATLAS_JOE[2], v1 = ATLAS_JOE[3];
            for (int f = 1; f >= -1; f -= 2)
            {
                const osg::Vec3 off(0, f * 0.019f, 0);
                const osg::Vec3 nn(0, (float)f, 0);
                // u runs left->right, v runs *down* the atlas
                // the object frame's x runs opposite to the reference's, so the lettering's u is
                // reversed to keep the words reading left to right
                const int i0 = tmp.addVertex(p0 + off, nn, osg::Vec4(1, 1, 1, 1), osg::Vec3(u1, v1, 1));
                const int i1 = tmp.addVertex(p1 + off, nn, osg::Vec4(1, 1, 1, 1), osg::Vec3(u0, v1, 1));
                const int i2 = tmp.addVertex(p2 + off, nn, osg::Vec4(1, 1, 1, 1), osg::Vec3(u0, v0, 1));
                const int i3 = tmp.addVertex(p3 + off, nn, osg::Vec4(1, 1, 1, 1), osg::Vec3(u1, v0, 1));
                if (f > 0) tmp.addQuad(i0, i1, i2, i3); else tmp.addQuad(i0, i3, i2, i1);
            }
        }
        // A-frame chalkboard at (1.95, 0, 1.45) yaw -0.35 (FishStand.js:327-344): two leaning panels
        {
            const float tilt = 0.24f, yaw = -0.35f;
            const osg::Vec3 base(-1.95f, 1.45f, 0.0f);
            const float cy = std::cos(yaw), sy = std::sin(yaw);
            for (int face = 1; face >= 0; --face)
            {
                const float sg = face ? 1.0f : -1.0f;
                const osg::Vec3 up(0.0f, -sg * std::sin(tilt), std::cos(tilt));
                const osg::Vec3 ex(cy, sy, 0.0f);
                const float hwid = 0.275f;
                const osg::Vec3 q0 = base + ex * (-hwid) + up * 0.065f;
                const osg::Vec3 q1 = base + ex * (hwid) + up * 0.065f;
                const osg::Vec3 q2 = base + ex * (hwid) + up * 0.845f;
                const osg::Vec3 q3 = base + ex * (-hwid) + up * 0.845f;
                osg::Vec3 n = (q1 - q0) ^ (q3 - q0); n.normalize();
                // the price side faces +y (toward the customer); the back shows a blank slate
                const float u0 = face ? ATLAS_PRICES[0] : 0.99f, v0 = face ? ATLAS_PRICES[1] : 0.99f;
                const float u1 = face ? ATLAS_PRICES[2] : 1.0f, v1 = face ? ATLAS_PRICES[3] : 1.0f;
                const int i0 = tmp.addVertex(q0, n, osg::Vec4(1, 1, 1, 1), osg::Vec3(u1, v1, 2));
                const int i1 = tmp.addVertex(q1, n, osg::Vec4(1, 1, 1, 1), osg::Vec3(u0, v1, 2));
                const int i2 = tmp.addVertex(q2, n, osg::Vec4(1, 1, 1, 1), osg::Vec3(u0, v0, 2));
                const int i3 = tmp.addVertex(q3, n, osg::Vec4(1, 1, 1, 1), osg::Vec3(u1, v0, 2));
                tmp.addQuad(i0, i1, i2, i3);
            }
        }
        // the scale's enamel dial: r = 0.088 at (0.62, 0.866, 1.70), facing +y
        {
            const osg::Vec3 c(-0.62f, 0.866f, 1.70f);
            const float r = 0.088f;
            const int seg = 20;
            const float uc = (ATLAS_DIAL[0] + ATLAS_DIAL[2]) * 0.5f;
            const float vc = (ATLAS_DIAL[1] + ATLAS_DIAL[3]) * 0.5f;
            int first = -1, prev = -1;
            for (int i = 0; i <= seg; ++i)
            {
                const float a = (float)i / seg * 6.2831853f;
                const float x = std::cos(a) * r, z = std::sin(a) * r;
                const float uu = uc - (x / r) * (ATLAS_DIAL[2] - ATLAS_DIAL[0]) * 0.5f;
                const float vv = vc - (z / r) * (ATLAS_DIAL[3] - ATLAS_DIAL[1]) * 0.5f;
                const int idx = tmp.addVertex(c + osg::Vec3(x, 0.0f, z), osg::Vec3(0, 1, 0),
                                              osg::Vec4(1, 1, 1, 1), osg::Vec3(uu, vv, 3));
                if (first < 0) first = idx;
                else tmp.addTriangle(first, prev, idx);
                prev = idx;
            }
        }
        // stall object space -> scene
        const osg::Matrixd m = matrix();
        appendTransformed(mb, tmp, m);
    }
}

// ---------------------------------------------------------------------------------------------
// The beach: Village.js:269 _beachProps. Positions, yaws and colours are the reference's; the
// ground height under every one comes from the same island function the terrain uses.
// ---------------------------------------------------------------------------------------------
namespace twBeach
{
    static osg::Vec3 ground(float refX, float refZ)
    {
        const float sx = twWorldX(refX);
        return osg::Vec3(sx, refZ, islandHeight(sx, refZ));
    }

    // sRGB hex -> linear, the reference's lin()
    static osg::Vec4 lin(unsigned hex)
    {
        float c[3] = { (float)((hex >> 16) & 255), (float)((hex >> 8) & 255), (float)(hex & 255) };
        for (int i = 0; i < 3; ++i)
        {
            c[i] /= 255.0f;
            c[i] = (c[i] <= 0.04045f) ? c[i] / 12.92f : std::pow((c[i] + 0.055f) / 1.055f, 2.4f);
        }
        return osg::Vec4(c[0], c[1], c[2], 1.0f);
    }

    // A bleached driftwood log: a bent, tapered sweep with a couple of broken branch stubs.
    // (The reference scatters these from DebrisPlacement.js with its own seeded RNG; two logs are
    // placed here where the title frame shows them, and the report says so.)
    static void driftwood(PropBuilder& B, const osg::Vec3& g, float yaw, float len, float r,
                          std::mt19937& rng)
    {
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        const osg::Vec3 ax(std::cos(yaw), std::sin(yaw), 0);
        const osg::Vec3 side(-std::sin(yaw), std::cos(yaw), 0);
        const osg::Vec4 col = osg::Vec4(osg::Vec3(0.50f, 0.455f, 0.395f) * (0.85f + 0.25f * u(rng)), 1);
        std::vector<osg::Vec3> pts;
        const int n = 7;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float)i / n;
            const float bend = std::sin(t * 3.14159265f) * 0.06f;
            pts.push_back(g + ax * ((t - 0.5f) * len) + side * bend + osg::Vec3(0, 0, r * 0.9f));
        }
        for (int i = 0; i < n; ++i)
        {
            const float t0 = (float)i / n, t1 = (float)(i + 1) / n;
            const float r0 = r * (0.55f + 0.45f * std::sin(3.14159265f * t0));
            const float r1 = r * (0.55f + 0.45f * std::sin(3.14159265f * t1));
            B.beam(pts[i], pts[i + 1], r0, r0, col, 0.0f);
            B.beam(pts[i] + osg::Vec3(0, 0, r0), pts[i + 1] + osg::Vec3(0, 0, r1), r1, r1, col, 0.0f);
        }
        // a broken branch
        B.beam(pts[3], pts[3] + side * 0.55f + osg::Vec3(0, 0, 0.30f), r * 0.35f, r * 0.35f, col, 0.0f);
    }

    static void add(PropBuilder& B, std::mt19937& rng)
    {
        std::uniform_real_distribution<float> u(0.0f, 1.0f);

        // ---- rowboats (Village.js:278-304): two upturned pair west of the stall, one by the pier
        struct Boat { float x, z, ry; bool up; unsigned hull, bottom; };
        const Boat boats[4] = {
            { 46.8f - 26.0f, -57.2f, 0.35f, true, 0x2f8f9a, 0xa0402e },
            { 43.9f - 26.0f, -59.8f, 0.55f, true, 0xe9e4d6, 0x2e5f86 },
            { 63.5f, -55.6f, -0.35f, false, 0xd8c35a, 0x3e6f5a },
            { 84.6f, -53.2f, 0.45f, false, 0xd0e4ea, 0xb04a30 },
        };
        for (int i = 0; i < 4; ++i)
        {
            const Boat& b = boats[i];
            const osg::Vec3 g = ground(b.x, b.z);
            twProp::rowboat(B, g + osg::Vec3(0, 0, b.up ? 0.0f : 0.05f), -b.ry, 4.1f, 1.38f, 0.52f,
                            b.up, lin(b.hull), lin(b.bottom));
        }

        // ---- posts with a rope between them (Village.js:378-391)
        for (int i = 0; i < 5; ++i)
        {
            const float x = 57.8f + i * 1.6f, z = -67.8f - i * 0.25f;
            const osg::Vec3 g = ground(x, z);
            B.cone(g + osg::Vec3(0, 0, -0.4f), 0.06f, 0.07f, 1.65f, 6,
                   osg::Vec4(osg::Vec3(0.50f, 0.455f, 0.395f) * (0.9f + 0.2f * u(rng)), 1), 0.0f);
            if (i > 0)
            {
                const float px = 57.8f + (i - 1) * 1.6f, pz = -67.8f - (i - 1) * 0.25f;
                const osg::Vec3 ga = ground(px, pz);
                std::vector<osg::Vec3> rp;
                rp.push_back(ga + osg::Vec3(0, 0, 1.15f));
                rp.push_back((ga + g) * 0.5f + osg::Vec3(0, 0, 0.95f));
                rp.push_back(g + osg::Vec3(0, 0, 1.15f));
                B.tube(rp, 0.014f, 4, twCol::rope, 0.0f);
            }
        }

        // ---- loose buoys and rope coils on the sand (Village.js:366-375)
        struct BuoyWhere { float x, z; int kind; float tilt; };
        const BuoyWhere buoyAt[5] = { { 60.8f, -60.3f, 0, 1.4f }, { 61.3f, -60.9f, 2, 1.4f },
                                      { 66.2f, -58.4f, 0, 1.4f }, { 89.6f, -51.2f, 0, 1.4f },
                                      { 45.2f, -62.3f, 2, 1.4f } };
        const osg::Vec4 pal[4][2] = { { twCol::orange, twCol::white }, { twCol::red, twCol::white },
                                      { twCol::yellow, twCol::black }, { twCol::white, twCol::blue } };
        for (int i = 0; i < 5; ++i)
        {
            const int p = (int)(u(rng) * 4.0f) % 4;
            twProp::buoy(B, ground(buoyAt[i].x, buoyAt[i].z), u(rng) * 6.0f, pal[p][0], pal[p][1],
                         buoyAt[i].kind, buoyAt[i].tilt);
        }
        twProp::ropeCoil(B, ground(59.6f, -59.2f), 0.08f, 0.34f, 5, twCol::rope);
        twProp::ropeCoil(B, ground(90.4f, -52.4f), 0.08f, 0.28f, 4, twCol::ropeBlue);

        // ---- net drying racks (Village.js:311-326)
        struct Rack { float x, z, ry; unsigned tint; };
        const Rack racks[3] = { { 41.8f, -64.2f, 0.25f, 0x3f6f5f },
                                { 74.6f, -58.6f, -0.12f, 0x2f5f8a },
                                { 86.4f, -64.0f, 0.30f, 0xb0553a } };
        for (int i = 0; i < 3; ++i)
            twProp::netRack(B, ground(racks[i].x, racks[i].z), -racks[i].ry, 3.2f, lin(racks[i].tint));

        // ---- fish drying rack between the huts (Village.js:329): A-frame and its three bars
        {
            const osg::Vec3 g = ground(73.8f, -69.5f);
            const float yaw = -0.20f;
            const osg::Vec3 ax(std::cos(yaw), std::sin(yaw), 0);
            const osg::Vec3 sd(-std::sin(yaw), std::cos(yaw), 0);
            for (int s = -1; s <= 1; s += 2)
            {
                B.beam(g + ax * (s * 1.3f) + sd * -0.7f + osg::Vec3(0, 0, -0.2f),
                       g + ax * (s * 1.3f) + sd * 0.05f + osg::Vec3(0, 0, 2.05f),
                       0.035f, 0.030f, twCol::timber * 0.9f, 0.0f);
                B.beam(g + ax * (s * 1.3f) + sd * 0.7f + osg::Vec3(0, 0, -0.2f),
                       g + ax * (s * 1.3f) + sd * -0.05f + osg::Vec3(0, 0, 2.05f),
                       0.035f, 0.030f, twCol::timber * 0.9f, 0.0f);
            }
            const float barZ[3] = { 1.95f, 1.25f, 1.25f };
            const float barO[3] = { 0.0f, -0.36f, 0.36f };
            for (int i = 0; i < 3; ++i)
                B.beam(g + ax * -1.45f + sd * barO[i] + osg::Vec3(0, 0, barZ[i]),
                       g + ax * 1.45f + sd * barO[i] + osg::Vec3(0, 0, barZ[i]),
                       0.025f, 0.025f, twCol::timber * 0.95f, 0.0f);
        }

        // ---- crates, traps and barrels around the pier foot and the huts (Village.js:354-363)
        struct Clutter { int kind; float x, z, ry, stack; };   // 0 crate 1 trap 2 barrel
        const Clutter cl[] = {
            { 2, 55.0f + 2.40f, -62.40f, 0.40f, 0 }, { 2, 55.0f + 3.05f, -62.90f, 1.90f, 0 },
            { 0, 55.0f + 2.60f, -61.20f, 0.10f, 0 }, { 0, 55.0f + 2.65f, -61.25f, 0.40f, 0.40f },
            { 1, 55.0f - 2.60f, -61.00f, 0.05f, 0 }, { 1, 55.0f - 2.65f, -61.60f, 0.08f, 0 },
            { 1, 55.0f - 2.60f, -61.30f, 0.20f, 0.31f }, { 0, 55.0f - 3.40f, -62.40f, 0.60f, 0 },
            { 1, 64.50f, -61.60f, 0.30f, 0 }, { 1, 65.30f, -61.20f, 0.15f, 0 },
            { 1, 64.90f, -61.40f, 0.50f, 0.31f }, { 1, 64.60f, -61.50f, 1.90f, 0.62f },
            { 2, 71.30f, -62.30f, 0.10f, 0 }, { 0, 71.10f, -61.20f, 0.30f, 0 },
            { 0, 71.90f, -61.40f, 1.30f, 0 },
            { 1, 83.20f, -67.40f, 0.40f, 0 }, { 1, 83.90f, -67.90f, 0.20f, 0 },
            { 2, 82.60f, -68.90f, 0.70f, 0 },
            { 0, 88.00f, -53.00f, 0.20f, 0 }, { 0, 88.10f, -53.00f, 0.60f, 0.40f },
            { 2, 89.00f, -52.20f, 0.30f, 0 },
            { 1, 34.60f, -68.60f, 0.30f, 0 }, { 1, 35.30f, -68.20f, 0.10f, 0 },
            { 0, 39.60f, -68.90f, 0.50f, 0 },
        };
        const int nCl = (int)(sizeof(cl) / sizeof(cl[0]));
        for (int i = 0; i < nCl; ++i)
        {
            const Clutter& c = cl[i];
            const osg::Vec3 g = ground(c.x, c.z);
            const osg::Vec3 p = g + osg::Vec3(0, 0, c.stack - 0.02f);
            const osg::Vec4 tn(0.82f + 0.26f * u(rng), 0.84f + 0.18f * u(rng), 0.80f + 0.18f * u(rng), 1);
            if (c.kind == 0) twProp::crate(B, p, -c.ry, twCol::timber * tn.x());
            else if (c.kind == 1) twProp::trap(B, p, -c.ry, twCol::timber * tn.x());
            else twProp::barrel(B, p, -c.ry, tn);
        }

        // ---- driftwood on the sand in front of the hut, where the title frame shows it
        driftwood(B, ground(71.6f, -61.6f), -0.75f, 3.4f, 0.17f, rng);
        driftwood(B, ground(58.2f, -57.9f), 0.35f, 1.9f, 0.10f, rng);

        // ---- plaza fixtures (Village.js:246-261): two painted benches, the lamp post and two
        // barrels around the market stall. The reference bake's 3.2 m footprint filter dropped
        // the stall and these fixtures from the village mesh (the plaza read empty in the port,
        // where the reference shows a bench and a lamp in front of the stall). The market stall
        // itself is in village.inc (it needs the thatch material); the plaza lamp's light is
        // already in local_lights.inc at the same spot.
        {
            struct BenchAt { float x, z, ry; unsigned color; };
            const BenchAt benches[2] = { { 36.2f, -108.2f, 0.9f, 0x4f8fa0 },
                                         { 45.8f, -108.6f, -0.85f, 0xb05a45 } };
            // reference local (lx, up, lz) -> port world: x = -x_ref, y = z_ref (see twStall::matrix)
            for (int i = 0; i < 2; ++i)
            {
                const BenchAt& b = benches[i];
                const osg::Vec3 g = ground(b.x, b.z);
                const float cy = std::cos(b.ry), sy = std::sin(b.ry);
                const float pyaw = b.ry + 3.14159265f;   // port-frame yaw of the bench length axis
                auto at = [&](float lx, float ly, float lz) {
                    return osg::Vec3(-(b.x + lx * cy + lz * sy), b.z - lx * sy + lz * cy, g.z() + ly);
                };
                const osg::Vec4 paint = lin(b.color), leg = osg::Vec4(0.34f, 0.285f, 0.225f, 1);
                const float len = 1.6f;
                for (int k = 0; k < 3; ++k)   // seat slats
                    B.boxYaw(at(0, 0.44f, -0.13f + k * 0.13f), osg::Vec3(len * 0.5f, 0.055f, 0.02f),
                             pyaw, paint, 0.0f);
                for (int sx = -1; sx <= 1; sx += 2)
                {
                    const float lx = sx * (len * 0.5f - 0.15f);
                    for (int sz = -1; sz <= 1; sz += 2)
                        B.boxYaw(at(lx, 0.21f, sz * 0.13f), osg::Vec3(0.035f, 0.035f, 0.21f), pyaw,
                                 leg, 1.0f);
                    B.boxYaw(at(lx, 0.40f, 0.0f), osg::Vec3(0.03f, 0.2f, 0.025f), pyaw, leg, 2.0f);
                    B.beam(at(lx, 0.42f, -0.2f), at(lx, 0.9f, -0.28f), 0.03f, 0.025f, leg, 0.0f);
                }
                B.boxYaw(at(0, 0.68f, -0.245f), osg::Vec3(len * 0.5f, 0.015f, 0.05f), pyaw, paint, 0.0f);
                B.boxYaw(at(0, 0.84f, -0.27f), osg::Vec3(len * 0.5f, 0.015f, 0.05f), pyaw, paint, 0.0f);
            }
            // plaza lamp post (Village.js:252): ref (44.3, -106.2), arm yaw -2.4, 3.3 m
            {
                const osg::Vec3 g = ground(44.3f, -106.2f);
                twProp::lampPost(B, g, -2.4f, 3.3f);
            }
            // three extra path lights toward the upper houses (Village.js:487): the warm sources
            // already sit in local_lights.inc at these spots; the low post + lantern fixtures were
            // missing (the reference bake's 3.2 m footprint filter dropped them with the plaza
            // lamp). pathLight's datum is ground - 0.25, like the reference call.
            {
                static const float kPathRef[3][2] = { { 33.5f, -125.5f }, { 48.0f, -130.5f },
                                                      { 42.0f, -142.0f } };
                for (int k = 0; k < 3; ++k)
                {
                    const osg::Vec3 g = ground(kPathRef[k][0], kPathRef[k][1]);
                    twProp::pathLight(B, g + osg::Vec3(0, 0, -0.25f), 0.25f + 0.19f * k);
                }
            }
            // two barrels by the market stall (Village.js:256)
            {
                static const float kBarrels[2][2] = { { 37.4f, -115.6f }, { 38.1f, -116.1f } };
                for (int k = 0; k < 2; ++k)
                {
                    const osg::Vec3 g = ground(kBarrels[k][0], kBarrels[k][1]);
                    const osg::Vec4 tn(0.88f + 0.12f * u(rng), 0.86f + 0.08f * u(rng),
                                       0.82f + 0.10f * u(rng), 1);
                    twProp::barrel(B, g + osg::Vec3(0, 0, -0.02f), -0.4f - 0.3f * k, tn);
                }
            }
            // picket / rail fences (Village.js:402-413 fenceAt): the reference has a white picket
            // fence at the left of house A's yard, a cream picket run right of C, and two rail
            // fences along the upper path; the reference bake dropped them with the other
            // footprints. Posts every ~2 m, two rails, and 14 cm pickets on the painted runs.
            struct FenceRun { float pts[3][2]; int n; bool picket; unsigned tint; };
            const FenceRun fences[4] = {
                { { { 5.2f, -101.5f }, { 5.6f, -108.5f }, { 9.0f, -111.2f } }, 3, true, 0xf3efe6 },
                { { { 21.5f, -124.0f }, { 23.6f, -131.5f }, { 22.8f, -135.5f } }, 3, false, 0 },
                { { { 70.0f, -102.5f }, { 72.5f, -106.0f }, { 0.0f, 0.0f } }, 2, true, 0xe9dfc6 },
                { { { 86.5f, -150.0f }, { 87.8f, -158.5f }, { 0.0f, 0.0f } }, 2, false, 0 },
            };
            for (int f = 0; f < 4; ++f)
            {
                const FenceRun& F = fences[f];
                const osg::Vec4 tint = F.picket ? lin(F.tint) : osg::Vec4(1, 1, 1, 1);
                const float seed = 0.37f + f * 0.21f;
                for (int s = 0; s + 1 < F.n; ++s)
                {
                    const float x0 = F.pts[s][0], z0 = F.pts[s][1];
                    const float x1 = F.pts[s + 1][0], z1 = F.pts[s + 1][1];
                    const float L = std::sqrt((x1 - x0) * (x1 - x0) + (z1 - z0) * (z1 - z0));
                    const int n = std::max(1, (int)std::lround(L / 2.0f));
                    const float ry = std::atan2(x1 - x0, z1 - z0);
                    const float pyaw = ry + 1.5707963f;   // port yaw of a plank along the run
                    for (int i = 0; i <= n; ++i)
                    {
                        if (s > 0 && i == 0) continue;
                        const float t = (float)i / n;
                        const float rx = x0 + (x1 - x0) * t, rz = z0 + (z1 - z0) * t;
                        const osg::Vec3 g = ground(rx, rz);
                        B.boxYaw(osg::Vec3(-rx, rz, g.z() + 0.42f), osg::Vec3(0.045f, 0.045f, 0.55f),
                                 0.0f, tint, 0.0f);
                    }
                    for (int i = 0; i < n; ++i)
                    {
                        const float ta = (float)i / n, tb = (float)(i + 1) / n;
                        const float ax = x0 + (x1 - x0) * ta, az = z0 + (z1 - z0) * ta;
                        const float bx = x0 + (x1 - x0) * tb, bz = z0 + (z1 - z0) * tb;
                        const osg::Vec3 ga = ground(ax, az), gb = ground(bx, bz);
                        const float rys[2] = { F.picket ? 0.25f : 0.35f, F.picket ? 0.70f : 0.78f };
                        for (int r = 0; r < 2; ++r)
                            B.beam(osg::Vec3(-ax, az, ga.z() + rys[r]),
                                   osg::Vec3(-bx, bz, gb.z() + rys[r]), 0.03f, 0.08f, tint, 0.0f);
                        if (F.picket)
                        {
                            const float L2 = std::sqrt((bx - ax) * (bx - ax) + (bz - az) * (bz - az));
                            const int np = (int)std::floor(L2 / 0.14f);
                            for (int k = 0; k < np; ++k)
                            {
                                const float tt = (k + 0.5f) / np;
                                const float rx = ax + (bx - ax) * tt, rz = az + (bz - az) * tt;
                                const float gz = ga.z() + (gb.z() - ga.z()) * tt;
                                const float h = 0.9f + (float)((k * 7 + i * 3) % 5) * 0.012f;
                                B.boxYaw(osg::Vec3(-rx, rz, gz + h * 0.5f - 0.05f),
                                         osg::Vec3(0.0375f, 0.011f, h * 0.5f), pyaw, tint, 0.0f);
                            }
                        }
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Photoscanned props (the reference's props.bin). The bake writes one OBJ per prop plus a catalog;
// this loads them through osgDB and stamps instances. Everything else in the scene is procedural,
// so the scan path is its own geometry with its own program (prop.vert/prop.frag) and the atlas.
// ---------------------------------------------------------------------------------------------
namespace twScan
{
    // The scanned props live under the demo's asset root, which is resolved at run time from
    // TW_ASSET_DIR (g_assetDir, set in main() before the scene is built; props.inc is included after
    // its declaration). props.inc calls `twScan::load(twScan::DIR)`, so DIR is a proxy that builds
    // g_assetDir + "props/" when that call is made -- a plain string member would be initialised
    // during static initialisation, long before main() knows the root.
    struct DirProxy
    {
        operator std::string() const { return g_assetDir + "props/"; }
    };
    static const DirProxy DIR = {};

    struct PropMesh
    {
        std::vector<osg::Vec3> pos, nrm;
        std::vector<osg::Vec2> uv;
        std::vector<unsigned> idx;
    };
    static std::map<std::string, PropMesh> g_mesh;
    static bool g_tried = false;

    static void collect(osg::Node* node, PropMesh& out)
    {
        osg::Group* g = node->asGroup();
        osg::Geode* geode = node->asGeode();
        if (geode)
        {
            for (unsigned i = 0; i < geode->getNumDrawables(); ++i)
            {
                osg::Geometry* geom = geode->getDrawable(i)->asGeometry();
                if (!geom) continue;
                osg::Vec3Array* v = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
                osg::Vec3Array* n = dynamic_cast<osg::Vec3Array*>(geom->getNormalArray());
                if (!v || !n) continue;
                const unsigned base = (unsigned)out.pos.size();
                osg::Vec2Array* t2 = dynamic_cast<osg::Vec2Array*>(geom->getTexCoordArray(0));
                osg::Vec3Array* t3 = dynamic_cast<osg::Vec3Array*>(geom->getTexCoordArray(0));
                for (unsigned k = 0; k < v->size(); ++k)
                {
                    out.pos.push_back((*v)[k]);
                    out.nrm.push_back((*n)[k]);
                    if (t2 && k < t2->size()) out.uv.push_back((*t2)[k]);
                    else if (t3 && k < t3->size()) out.uv.push_back(osg::Vec2((*t3)[k].x(), (*t3)[k].y()));
                    else out.uv.push_back(osg::Vec2(0, 0));
                }
                for (unsigned k = 0; k < geom->getNumPrimitiveSets(); ++k)
                {
                    osg::PrimitiveSet* ps = geom->getPrimitiveSet(k);
                    if (osg::DrawElementsUInt* e = dynamic_cast<osg::DrawElementsUInt*>(ps))
                        for (unsigned j = 0; j < e->size(); ++j) out.idx.push_back(base + (*e)[j]);
                    else if (osg::DrawElementsUShort* e16 = dynamic_cast<osg::DrawElementsUShort*>(ps))
                        for (unsigned j = 0; j < e16->size(); ++j) out.idx.push_back(base + (*e16)[j]);
                    else if (osg::DrawElementsUByte* e8 = dynamic_cast<osg::DrawElementsUByte*>(ps))
                        for (unsigned j = 0; j < e8->size(); ++j) out.idx.push_back(base + (*e8)[j]);
                    else if (ps->getMode() == GL_TRIANGLES)
                        for (unsigned j = 0; j + 2 < ps->getNumIndices(); j += 3)
                        {
                            out.idx.push_back(base + ps->index(j));
                            out.idx.push_back(base + ps->index(j + 1));
                            out.idx.push_back(base + ps->index(j + 2));
                        }
                }
            }
        }
        if (g) for (unsigned i = 0; i < g->getNumChildren(); ++i) collect(g->getChild(i), out);
        (void)geode;
    }

    // Load every OBJ named in props_catalog.txt. Returns how many props came back.
    static int load(const std::string& dir)
    {
        if (g_tried) return (int)g_mesh.size();
        g_tried = true;
        std::ifstream cat((dir + "props_catalog.txt").c_str());
        if (!cat)
        {
            OSG_WARN << "[Tidewater] props_catalog.txt missing in " << dir << std::endl;
            return 0;
        }
        std::string line;
        while (std::getline(cat, line))
        {
            if (line.empty() || line[0] == '#') continue;
            char name[64] = { 0 };
            int cell = 0, vc = 0, ic = 0;
            if (std::sscanf(line.c_str(), "%63s %d %d %d", name, &cell, &vc, &ic) != 4) continue;
            // osgVerse loads OBJ through the verse_mesh plugin; use the pseudo extension so the
            // registry resolves it without a registered osgdb_obj plugin / extension alias.
            osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(dir + "meshes/" + name + ".obj.verse_mesh");
            if (!node) { OSG_WARN << "[Tidewater] scanned prop missing: " << name << std::endl; continue; }
            PropMesh pm;
            collect(node.get(), pm);
            if (pm.idx.empty()) { OSG_WARN << "[Tidewater] scanned prop empty: " << name << std::endl; continue; }
            g_mesh[name] = pm;
        }
        OSG_NOTICE << "[Tidewater] scanned props loaded: " << g_mesh.size() << " meshes, "
                   << "atlas 2048^2" << std::endl;
        return (int)g_mesh.size();
    }

    // prop space (Y up) -> the parent frame (Z up): rotate by the reference's YXZ Euler
    // (StallKit.js place(): yaw about Y, then pitch about X, then roll about Z), then map
    // (x,y,z) -> (-x, z, y). The mapping is a rotation, so normals and winding survive it.
    static inline osg::Vec3 place(const osg::Vec3& p, float yaw, float rx, float rz)
    {
        osg::Vec3 q = p;
        if (rz != 0.0f)
        {
            const float c = std::cos(rz), s = std::sin(rz);
            q = osg::Vec3(q.x() * c - q.y() * s, q.x() * s + q.y() * c, q.z());
        }
        if (rx != 0.0f)
        {
            const float c = std::cos(rx), s = std::sin(rx);
            q = osg::Vec3(q.x(), q.y() * c - q.z() * s, q.y() * s + q.z() * c);
        }
        if (yaw != 0.0f)
        {
            const float c = std::cos(yaw), s = std::sin(yaw);
            q = osg::Vec3(q.x() * c + q.z() * s, q.y(), -q.x() * s + q.z() * c);
        }
        return osg::Vec3(-q.x(), q.z(), q.y());
    }

    static void stamp(MeshBuilder& mb, const std::string& name, const osg::Vec3& pos,
                      float yaw, float rx, float rz, float scale, const osg::Vec4& tint)
    {
        std::map<std::string, PropMesh>::iterator it = g_mesh.find(name);
        if (it == g_mesh.end()) return;
        const PropMesh& pm = it->second;
        const int base = (int)mb.vertices->size();
        for (size_t i = 0; i < pm.pos.size(); ++i)
        {
            const osg::Vec3 p = place(pm.pos[i] * scale, yaw, rx, rz) + pos;
            const osg::Vec3 n = place(pm.nrm[i], yaw, rx, rz);
            mb.addVertex(p, n, tint, osg::Vec3(pm.uv[i].x(), pm.uv[i].y(), 0.0f));
        }
        for (size_t i = 0; i + 2 < pm.idx.size(); i += 3)
            mb.addTriangle(base + (int)pm.idx[i], base + (int)pm.idx[i + 1], base + (int)pm.idx[i + 2]);
    }

    // Every scanned instance in the scene. Positions are in the reference's own object space
    // (x across, y up, z depth) so they can be copied from the source line by line; `frame` is who
    // owns that space: 0 = the scene, 1 = Joe's stall.
    //
    // The stall's own geometry is built in the port's stall frame (x across, y depth toward the
    // customer, z up), which is the reference stall local frame rotated by (x,y,z)->(-x,z,y); the
    // float bunch, e.g., is at reference x = -1.36 and built at port x = +1.36. Therefore a child
    // at reference (x, y_up, z_depth) belongs at port local (-x, z_depth, y_up): the table's x is
    // already the port-local x (= -reference x, e.g. FishStand.js place(-1.85, 0, 0.25) -> 1.85).
    // The Euler angles are the reference's: yaw = ry, rx = rx, rz = rz (FishStand.js calls with
    // only yaw pass 0; the knife lies flat with rx = -PI/2, the hat tilts on its nail with
    // rx = PI/2 - 0.3, the lifebuoy leans with rz = 0.1).
    struct Inst { const char* name; int frame; float x, y, z, yaw, rx, rz, scale; };

    static void build(MeshBuilder& mb)
    {
        const float HPI = 1.57079633f;
        static const Inst inst[] = {
            // StallKit / FishStand.js: the stall's crates, bucket, board, knife, lifebuoy, lantern,
            // and the old hat on its nail (port-local x/y/z, angles as in the reference)
            { "wooden_crate_01", 1, 1.85f, 0.000f, 0.25f, 1.6308f, 0.0f, 0.0f, 1.0f },
            { "wooden_crate_01", 1, 1.84f, 0.335f, 0.28f, 1.4708f, 0.0f, 0.0f, 1.0f },
            { "wooden_crate_02", 1, -1.80f, 0.000f, -0.20f, 0.0300f, 0.0f, 0.0f, 1.0f },
            { "wooden_bucket_01", 1, -1.55f, 0.000f, 1.05f, 0.7000f, 0.0f, 0.0f, 1.0f },
            { "wooden_cutting_board", 1, -0.32f, 1.045f, 0.88f, 0.1200f, 0.0f, 0.0f, 1.0f },
            { "fish_knife", 1, -0.30f, 1.094f, 0.84f, 1.1000f, -HPI, 0.0f, 1.0f },
            { "lifebuoy", 1, -1.345f, 1.050f, -0.30f, 1.6008f, 0.0f, 0.1f, 1.0f },
            { "wooden_lantern_01", 1, 0.90f, 1.640f, 0.10f, 0.4000f, 0.0f, 0.0f, 1.0f },
            { "fishermans_hat", 1, 0.40f, 1.720f, -0.73f, 0.2000f, HPI - 0.3f, 0.0f, 1.0f },
        };
        const int n = (int)(sizeof(inst) / sizeof(inst[0]));
        for (int i = 0; i < n; ++i)
        {
            const Inst& s = inst[i];
            // reference stall local (x across, y up, z depth) -> the stall's port frame
            // (x, depth, up), then the stall's world matrix; the child rotation is applied by
            // stamp() in the reference axes and the stall yaw is added there.
            const osg::Vec3 local(s.x, s.z, s.y);
            const osg::Vec3 world = twStall::toScene(local);
            stamp(mb, s.name, world, twStall::toSceneYaw(s.yaw), s.rx, s.rz, s.scale,
                  osg::Vec4(1, 1, 1, 1));
        }
    }
}

#endif
