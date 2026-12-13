#include "valdrada_bethesda.h"
#include "valdrada_kit.h"
#include "valdrada_placement.h"
#include <readerwriter/Ctl1GroundFilter.h>
#include <osg/Geode>
#include <osg/Notify>
#include <cmath>

namespace
{
    using namespace valdrada;

    // ---------------------------------------------------------------- the frame
    // city/cpBethesdaKit.js: C0 the fountain's centre in client (x, z), TH the
    // terrace's heading; +a runs toward the lake, +b across the terrace. The
    // scene stores north in +y, so every client z is negated here.
    static const double TH = 16.85 * 3.14159265358979 / 180.0;
    static const osg::Vec2 ORIGIN(31.313f, -976.286f);
    static const osg::Vec2 DIR_A((float)sin(TH), (float)cos(TH));   // (sin, -cos) in client
    static const osg::Vec2 DIR_B((float)cos(TH), (float)-sin(TH));  // (cos, sin) in client

    static osg::Vec2 at(double a, double b)
    { return ORIGIN + DIR_A * (float)a + DIR_B * (float)b; }

    // ---------------------------------------------------------------- the levels
    // the park's datum, the lower terrace 5.79 m under it, the lake 0.95 below that
    static const float PARK = 3.51f, DROP = 5.79f, FREE = 0.95f;
    static const float UPPER = PARK, LOWER = PARK - DROP, LAKE = LOWER - FREE;

    // ---------------------------------------------------------------- the plan
    // city/cpBethesdaKit.js PLAN (metres in the terrace frame)
    static const double RUN_A0 = -58.28;    // the grand staircases' top
    static const double SUP_A1 = -67.0;     // the upper terrace's south edge
    static const double FOOT_A = -40.6;     // the staircases' foot
    static const double LAND0 = -47.0, LAND1 = -51.88;   // their landing
    static const double LAKE_A = 23.8;      // the lake wall's inner face
    static const double SIDE_B = 23.8;      // the side walls' inner faces
    static const double BASIN_R = 14.63;    // the fountain's pool
    static const double STAIR_B0 = 12.58, STAIR_B1 = 23.6;

    static std::vector<osg::Vec2> terraceQuad(double margin = 0.0)
    {
        std::vector<osg::Vec2> q;
        q.push_back(at(RUN_A0 - margin, -SIDE_B - margin));
        q.push_back(at(LAKE_A + margin, -SIDE_B - margin));
        q.push_back(at(LAKE_A + margin, SIDE_B + margin));
        q.push_back(at(RUN_A0 - margin, SIDE_B + margin));
        return q;
    }

    static void boxAB(Batch& B, double a0, double a1, double b0, double b1,
                      float z0, float z1, const osg::Vec4& c)
    {
        boxAt(B, at((a0 + a1) * 0.5, (b0 + b1) * 0.5), DIR_A,
              (float)((a1 - a0) * 0.5), (float)(-(a1 - a0) * 0.5),
              (float)((b1 - b0) * 0.5), (float)(-(b1 - b0) * 0.5), z0, z1, c);
    }

    static void discAB(Batch& B, double ac, double bc, double r, float z, float thick,
                       const osg::Vec4& c, int sides = 40)
    {
        cylinderAt(B, at(ac, bc), (float)r, z, z + thick, c, sides);
    }

    // A ring: two walls and the annular top between them (a fountain's kerb).
    static void ringAB(Batch& B, double ac, double bc, double r0, double r1,
                       float z0, float z1, const osg::Vec4& c, int sides = 48)
    {
        osg::Vec2 ctr = at(ac, bc);
        std::vector<osg::Vec2> in(sides), out(sides);
        for (int i = 0; i < sides; ++i)
        {
            float a = 6.2831853f * i / sides;
            osg::Vec2 d(cosf(a), sinf(a));
            in[i] = ctr + d * (float)r0;
            out[i] = ctr + d * (float)r1;
        }
        for (int i = 0; i < sides; ++i)
        {
            int j = (i + 1) % sides;
            osg::Vec2 no = (out[i] + out[j]) * 0.5f - ctr; no.normalize();
            osg::Vec2 ni(-no.x(), -no.y());
            B.face(osg::Vec3(out[i], z0), osg::Vec3(out[j], z0), osg::Vec3(out[j], z1),
                   osg::Vec3(out[i], z1), osg::Vec3(no.x(), no.y(), 0.0f), c);
            B.face(osg::Vec3(in[i], z0), osg::Vec3(in[j], z0), osg::Vec3(in[j], z1),
                   osg::Vec3(in[i], z1), osg::Vec3(ni.x(), ni.y(), 0.0f), c);
            B.face(osg::Vec3(in[i], z1), osg::Vec3(in[j], z1), osg::Vec3(out[j], z1),
                   osg::Vec3(out[i], z1), osg::Vec3(0.0f, 0.0f, 1.0f), c);
        }
    }
}

void registerValdradaBethesdaGround()
{
    std::vector<std::string> sections;
    sections.push_back("asphalt"); sections.push_back("sidewalk"); sections.push_back("curb");
    sections.push_back("grass"); sections.push_back("grassU"); sections.push_back("path");
    sections.push_back("plaza"); sections.push_back("gravel"); sections.push_back("brick");
    sections.push_back("paintW"); sections.push_back("paintY"); sections.push_back("paintG");
    osgVerse::Ctl1GroundFilter::setSections(sections);

    // the trees and drives other layers place by data must stay out of the pit
    valdrada::addExclusion(terraceQuad(12.0));   // the crowns reach further than the trunks

    const std::vector<osg::Vec2> quad = terraceQuad();
    // The ground sections and the terrain grid inside the footprint both drop
    // to the lower terrace: a cut would leave the lawn's triangles open at the
    // rim, and the retaining walls cover the one-cell slope the sink leaves.
    // sunk 0.9 m below the lower terrace: the lawn's own relief otherwise pokes
    // through the paving and the pool
    // Only the level edit: the cut produced a handful of grass faces standing on
    // edge along the rim (the ground soup's large faces are not split cleanly by
    // the clipper yet), while sinking leaves a flat lawn band that the paving and
    // the retaining walls mostly cover.
    osgVerse::Ctl1GroundFilter::addCut(quad);                              // no rim fringe
    osgVerse::Ctl1GroundFilter::addLevelPolygon(quad, (LOWER - 2.4f) - UPPER);
    OSG_NOTICE << "[Valdrada] Bethesda: ground cut + terrain sink registered ("
               << LOWER << " m over a " << (LAKE_A - RUN_A0) << " x "
               << (2 * SIDE_B) << " m terrace)" << std::endl;
}

osg::Group* createValdradaBethesda()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_bethesda");

    Batch stone, deck, water, bronze, dark;
    const osg::Vec4 cStone = col(0.62f, 0.59f, 0.52f);   // the terrace's sandstone
    const osg::Vec4 cStoneD = col(0.50f, 0.47f, 0.41f);
    const osg::Vec4 cDeck = col(0.56f, 0.53f, 0.47f);
    const osg::Vec4 cWater = col(0.16f, 0.28f, 0.30f);
    const osg::Vec4 cBronze = col(0.28f, 0.34f, 0.26f);  // the Angel's patinated bronze
    const osg::Vec4 cDark = col(0.18f, 0.18f, 0.19f);

    // ---- the pit: the walls that hold the park up round the sunken terrace
    {
        const double t = 0.8;      // wall thickness, outside the footprint
        boxAB(stone, RUN_A0 - t, RUN_A0, -SIDE_B - t, SIDE_B + t, LOWER, UPPER, cStoneD);  // the south wall
        boxAB(stone, RUN_A0 - t, LAKE_A + t, SIDE_B, SIDE_B + t, LOWER, UPPER, cStoneD);   // east
        boxAB(stone, RUN_A0 - t, LAKE_A + t, -SIDE_B - t, -SIDE_B, LOWER, UPPER, cStoneD); // west
        boxAB(stone, LAKE_A, LAKE_A + t, -SIDE_B - t, SIDE_B + t, LOWER, UPPER, cStoneD);  // the lake wall
    }

    // ---- the Arcade: seven bays recessed into the south wall under the upper
    // terrace (the client's arcadeA/hallA1), between stone piers
    {
        const double face = RUN_A0 - 0.05;
        const int bays = 7;
        for (int i = 0; i < bays; ++i)
        {
            double bc = -11.57 + (i + 0.5) * (23.14 / bays);
            boxAB(dark, face - 1.5, face, bc - 1.25, bc + 1.25, LOWER + 0.05f, LOWER + 4.1f, cDark);
            boxAB(dark, face - 1.5, face, bc - 0.55, bc + 0.55, LOWER + 4.1f, LOWER + 4.75f, cDark);
            boxAB(stone, face - 1.6, face + 0.02, bc + 1.25, bc + 1.65, LOWER, LOWER + 4.9f, cStoneD);
        }
        boxAB(stone, face - 1.7, face + 0.02, -11.9, 11.9, LOWER + 4.75f, LOWER + 5.05f, cStone);
    }

    // ---- the lake beyond the wall: water at the level the client measured
    {
        const double a0 = LAKE_A + 0.9;
        boxAB(water, a0, a0 + 60.0, -45.0, 45.0, LAKE - 0.6f, LAKE, cWater);
        boxAB(stone, LAKE_A, a0, -SIDE_B - 0.8, SIDE_B + 0.8, LAKE - 0.2f, LOWER + 0.4f, cStoneD);
    }

    // ---- the inner facing: a footing just inside the pit's rim, hiding the
    // terrain grid's step (the grid is 16 m and its cliff lands a little inside
    // the polygon, in front of the retaining walls)
    {
        const double t = 1.8;
        boxAB(stone, RUN_A0, RUN_A0 + t, -SIDE_B, SIDE_B, LOWER, UPPER, cStoneD);
        boxAB(stone, RUN_A0, LAKE_A, SIDE_B - t, SIDE_B, LOWER, UPPER, cStoneD);
        boxAB(stone, RUN_A0, LAKE_A, -SIDE_B, -SIDE_B + t, LOWER, UPPER, cStoneD);
        boxAB(stone, LAKE_A - t, LAKE_A, -SIDE_B, SIDE_B, LOWER, UPPER, cStoneD);
    }

    // ---- the lower esplanade: the paving round the fountain and up to the stairs
    // the whole esplanade floor from the stairs' foot to the lake wall, and a
    // little wider than the pit so no stray ground face shows at its edges
    boxAB(deck, RUN_A0 - 0.5, LAKE_A, -SIDE_B - 0.6, SIDE_B + 0.6, LOWER, LOWER + 0.35f, cDeck);

    // ---- the grand staircases, two flights of 19 risers with a landing
    for (int side = -1; side <= 1; side += 2)
    {
        const double b0 = (side < 0) ? -STAIR_B1 : STAIR_B0;
        const double b1 = (side < 0) ? -STAIR_B0 : STAIR_B1;
        const int steps = 19;
        const double run = (LAND0 - FOOT_A) / steps;
        for (int i = 0; i < steps; ++i)
        {
            double a0 = FOOT_A + run * i, a1 = a0 + run + 0.02;
            float y = LOWER + (UPPER - LOWER) * 0.5f * (float)(i + 1) / (float)steps;
            boxAB(stone, a0, a1, b0, b1, LOWER - 0.2f, y, cStone);
        }
        boxAB(stone, LAND0, LAND1, b0, b1, LOWER - 0.2f, LOWER + (UPPER - LOWER) * 0.5f, cStone);
        const double run2 = (RUN_A0 - LAND1) / steps;
        for (int i = 0; i < steps; ++i)
        {
            double a0 = LAND1 + run2 * i, a1 = a0 + run2 + 0.02;
            float y = LOWER + (UPPER - LOWER) * (0.5f + 0.5f * (float)(i + 1) / (float)steps);
            boxAB(stone, a0, a1, b0, b1, LOWER - 0.2f, y, cStone);
        }
        // the parapets either side of the flights
        boxAB(stone, FOOT_A, RUN_A0, b0 - 0.9, b0, LOWER, UPPER + 1.0f, cStoneD);
        boxAB(stone, FOOT_A, RUN_A0, b1, b1 + 0.9, LOWER, UPPER + 1.0f, cStoneD);
    }

    // ---- the upper terrace behind the stairs
    boxAB(deck, SUP_A1, RUN_A0, -26.0, 26.0, UPPER - 0.4f, UPPER, cDeck);

    // ---- the fountain: 96 ft of pool, the upper basin and the Angel of the Waters
    {
        const float rim = LOWER + 0.85f;
        // the pool's kerb is a ring and the water sits down inside it
        ringAB(stone, 0.0, 0.0, BASIN_R, BASIN_R + 0.65f, LOWER + 0.30f, rim, cStone);
        discAB(water, 0.0, 0.0, BASIN_R - 0.05f, LOWER + 0.55f, 0.05f, cWater, 48);
        // the central rock, the upper basin it carries and the water dome
        cylinderAt(stone, at(0.0, 0.0), 3.4f, LOWER, LOWER + 1.15f, cStoneD, 16);
        discAB(stone, 0.0, 0.0, 4.6, LOWER + 1.15f, 0.45f, cStone, 24);
        discAB(water, 0.0, 0.0, 4.2, LOWER + 1.62f, 0.06f, cWater, 24);
        cylinderAt(stone, at(0.0, 0.0), 1.15f, LOWER + 1.6f, LOWER + 2.4f, cStone, 12);
        // the Angel: a tapering figure, head, and the two wings
        cylinderAt(bronze, at(0.0, 0.0), 0.72f, LOWER + 2.4f, LOWER + 3.3f, cBronze, 12);
        cylinderAt(bronze, at(0.0, 0.0), 0.55f, LOWER + 3.3f, LOWER + 4.7f, cBronze, 12);
        cylinderAt(bronze, at(0.0, 0.0), 0.30f, LOWER + 4.7f, LOWER + 5.05f, cBronze, 10);
        for (int side = -1; side <= 1; side += 2)
        {
            osg::Vec2 wing = at(0.0, side * 1.5);
            boxAt(bronze, wing, DIR_B, -0.35f, 0.35f, -0.06f, 0.06f,
                  LOWER + 3.75f, LOWER + 5.15f, cBronze);
        }
    }

    // ---- the balustrade along the upper terrace's north edge and the pit rim
    {
        const float top = UPPER + 1.05f;
        for (double b = -25.0; b <= 25.0; b += 2.4)          // the upper terrace's edge
        {
            cylinderAt(stone, at(RUN_A0 + 0.5, b), 0.16f, UPPER, top, cStone, 8);
        }
        boxAB(stone, RUN_A0 + 0.34, RUN_A0 + 0.66, -25.0, 25.0, top - 0.18f, top, cStone);
        // along the two side walls of the esplanade
        for (int side = -1; side <= 1; side += 2)
        {
            double b = side * (SIDE_B - 0.7);
            for (double a = RUN_A0 + 2.0; a <= LAKE_A - 1.0; a += 2.4)
            {
                if (a > FOOT_A && a < RUN_A0 && fabs(b) > STAIR_B0 - 1.0) continue;
                cylinderAt(stone, at(a, b), 0.14f, UPPER, UPPER + 0.95f, cStone, 8);
            }
            boxAB(stone, RUN_A0, LAKE_A, (float)(b - 0.16), (float)(b + 0.16),
                  UPPER + 0.78f, UPPER + 0.95f, cStone);
        }
    }

    // ---- the lamps at the stairheads (the four cast-iron posts of the drawing)
    for (int side = -1; side <= 1; side += 2)
    {
        for (int k = 0; k < 2; ++k)
        {
            double b = side * (STAIR_B0 - 1.4 - k * 1.2);
            cylinderAt(dark, at(RUN_A0 + 1.2, b), 0.10f, UPPER, UPPER + 3.0f, cDark, 8);
            boxAB(dark, RUN_A0 + 0.9, RUN_A0 + 1.5, b - 0.16, b + 0.16, UPPER + 3.0f, UPPER + 3.3f, cDark);
        }
    }

    addGeode(group.get(), "valdrada_bethesda_stone", stone, 0.85f, 0.0f);
    addGeode(group.get(), "valdrada_bethesda_deck", deck, 0.90f, 0.0f);
    addGeode(group.get(), "valdrada_bethesda_water", water, 0.15f, 0.0f);
    addGeode(group.get(), "valdrada_bethesda_bronze", bronze, 0.45f, 0.55f);
    addGeode(group.get(), "valdrada_bethesda_dark", dark, 0.55f, 0.35f);

    OSG_NOTICE << "[Valdrada] Bethesda: terrace at " << LOWER << " m, upper at " << UPPER
               << " m, fountain r = " << BASIN_R << " m" << std::endl;
    return group.release();
}
