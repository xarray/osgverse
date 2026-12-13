#include "valdrada_w125.h"
#include "valdrada_data.h"
#include "valdrada_kit.h"
#include <osg/Geode>
#include <osg/Notify>
#include <osg/io_utils>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using namespace valdrada;

    static bool loadText(const std::string& path, std::string& out)
    {
        std::ifstream in(path.c_str(), std::ios::binary);
        if (!in.good()) return false;
        std::stringstream ss; ss << in.rdbuf(); out = ss.str();
        return !out.empty();
    }

    static void parseNumbers(const std::string& s, std::vector<double>& out)
    {
        const char* p = s.c_str();
        while (*p)
        {
            while (*p && !(*p == '-' || *p == '+' || (*p >= '0' && *p <= '9'))) p++;
            if (!*p) break;
            char* end = NULL;
            double v = strtod(p, &end);
            if (end == p) { p++; continue; }
            out.push_back(v); p = end;
        }
    }

    static std::string sliceBlock(const std::string& s, size_t openIdx)
    {
        if (openIdx >= s.size() || s[openIdx] != '[') return std::string();
        int depth = 0;
        for (size_t i = openIdx; i < s.size(); ++i)
        {
            if (s[i] == '[') depth++;
            else if (s[i] == ']') { depth--; if (depth == 0) return s.substr(openIdx, i - openIdx + 1); }
        }
        return std::string();
    }

    // The Apollo Theater, 253 W 125th St: the measured frontage of
    // w125cData.js (APOLLO) and the facade's proportions (FACADE).
    struct ApolloSpec
    {
        // client (x east, z south) world coordinates
        double wx, wz, ex, ez, walk, height;
        // facade proportions in metres over the sidewalk
        double pier, pil;
        double win2[2], span[2], win3[2], frieze[2], cornice[2], bal[2];
        struct { double y0, y1, d, crest; } mq;
        struct { double y0, y1, w, t, off; } blade;
    };

    static ApolloSpec defaultApolloSpec()
    {
        ApolloSpec a;
        a.wx = 1769.0; a.wz = -2981.7; a.ex = 1781.9; a.ez = -2974.7;
        a.walk = 5.75; a.height = 20.0;
        a.pier = 1.2; a.pil = 0.83;
        a.win2[0] = 6.8; a.win2[1] = 10.0;
        a.span[0] = 10.0; a.span[1] = 11.2;
        a.win3[0] = 11.2; a.win3[1] = 15.4;
        a.frieze[0] = 15.8; a.frieze[1] = 17.0;
        a.cornice[0] = 17.0; a.cornice[1] = 18.0;
        a.bal[0] = 18.0; a.bal[1] = 20.0;
        a.mq.y0 = 4.35; a.mq.y1 = 6.95; a.mq.d = 4.2; a.mq.crest = 1.35;
        a.blade.y0 = 12.4; a.blade.y1 = 26.6; a.blade.w = 2.5; a.blade.t = 0.55; a.blade.off = 1.05;
        return a;
    }

    // The street frame of w125cData.js: origin on the north building line at
    // the Apollo's frontage midpoint, t east along 125th Street, b across it to
    // the south (b = 0 the north building line, north kerb 5.75, south kerb 24).
    struct StreetFrame
    {
        osg::Vec2 o, u, n;   // OSG (x east, y north): n points south
        StreetFrame()
        {
            o.set(1775.45f, 2978.2f);
            u.set(0.8746f, -0.4848f);
            n.set(-0.4848f, -0.8746f);
        }
        osg::Vec2 at(double t, double b) const { return o + u * (float)t + n * (float)b; }
    };

    struct Vendor { float t, b; int facing, kind; };

    static unsigned int buildVendors(osg::Group* group, const StreetFrame& sf,
                                     const std::vector<Vendor>& list, float y0)
    {
        if (list.empty()) return 0;
        Batch cloth, steel, wood, goods, dark;
        const osg::Vec4 cCloth = col(0.86f, 0.85f, 0.80f), cBlue = col(0.20f, 0.34f, 0.55f);
        const osg::Vec4 cSteel = col(0.55f, 0.56f, 0.58f), cWood = col(0.55f, 0.42f, 0.28f);
        const osg::Vec4 cGoods[4] = { col(0.62f, 0.16f, 0.14f), col(0.20f, 0.32f, 0.20f),
                                      col(0.75f, 0.62f, 0.20f), col(0.25f, 0.25f, 0.30f) };

        for (size_t i = 0; i < list.size(); ++i)
        {
            const Vendor& v = list[i];
            osg::Vec2 c = sf.at(v.t, v.b);
            osg::Vec2 u = sf.u;                     // along the street
            if (v.facing < 0) u = -u;
            osg::Vec2 b(u.y(), -u.x());
            float y = y0;

            // the trade table every stand has
            boxAt(wood, c, u, -0.8f, 0.8f, -0.4f, 0.4f, y + 0.70f, y + 0.76f, cWood);
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sz = -1; sz <= 1; sz += 2)
                    boxAt(dark, c + u * (sx * 0.7f) + b * (sz * 0.34f), u, -0.03f, 0.03f,
                          -0.03f, 0.03f, y, y + 0.70f, cSteel);
            // goods on the table: a few coloured crates
            for (int k = 0; k < 3; ++k)
            {
                osg::Vec2 p = c + u * ((k - 1) * 0.5f);
                boxAt(goods, p, u, -0.22f, 0.22f, -0.28f, 0.28f, y + 0.76f,
                      y + 0.76f + 0.14f + 0.05f * (k % 2), cGoods[(i + k) % 4]);
            }

            if (v.kind == 0)        // a pop-up tent: four legs and a canopy
            {
                for (int sx = -1; sx <= 1; sx += 2)
                    for (int sz = -1; sz <= 1; sz += 2)
                        boxAt(steel, c + u * (sx * 1.45f) + b * (sz * 1.15f), u, -0.03f, 0.03f,
                              -0.03f, 0.03f, y, y + 2.25f, cSteel);
                boxAt(cloth, c, u, -1.55f, 1.55f, -1.25f, 1.25f, y + 2.25f, y + 2.33f, cCloth);
                boxAt(cloth, c, u, -1.55f, 1.55f, -1.25f, -1.2f, y + 1.95f, y + 2.25f, cBlue);
                boxAt(cloth, c, u, -1.55f, 1.55f, 1.2f, 1.25f, y + 1.95f, y + 2.25f, cBlue);
            }
            else if (v.kind == 1)   // an umbrella
            {
                cylinderAt(steel, c, 0.035f, y, y + 2.15f, cSteel, 6);
                cylinderAt(cloth, c, 1.30f, y + 2.05f, y + 2.16f, cCloth, 12);
                cylinderAt(cloth, c, 0.55f, y + 2.16f, y + 2.38f, cCloth, 12);
            }
        }
        addGeode(group, "valdrada_w125_vendor_cloth", cloth, 0.95f, 0.0f);
        addGeode(group, "valdrada_w125_vendor_steel", steel, 0.40f, 0.65f);
        addGeode(group, "valdrada_w125_vendor_wood", wood, 0.80f, 0.0f);
        addGeode(group, "valdrada_w125_vendor_goods", goods, 0.85f, 0.0f);
        addGeode(group, "valdrada_w125_vendor_dark", dark, 0.60f, 0.30f);
        return (unsigned int)list.size();
    }


    // A rectangle of the street frame: [t0, t1] along 125th Street, [b0, b1]
    // across it (b grows to the south; the State Office plaza is at b < 0). The
    // slab's top is `z`, its sides 12 cm deep so the edge reads as a kerb.
    static void streetRect(Batch& B, const StreetFrame& sf, double t0, double t1,
                           double b0, double b1, float z, const osg::Vec4& cc)
    {
        osg::Vec2 c = sf.at((t0 + t1) * 0.5, (b0 + b1) * 0.5);
        float ht = (float)((t1 - t0) * 0.5), hb = (float)((b1 - b0) * 0.5);
        // the frame's "right of u" is the street frame's n, so a box in (u, b)
        boxAt(B, c, sf.u, -ht, ht, -hb, hb, z - 0.12f, z, cc);
    }

    static void streetPost(Batch& B, const StreetFrame& sf, double t, double b,
                           float r, float z0, float z1, const osg::Vec4& cc, int sides = 8)
    { cylinderAt(B, sf.at(t, b), r, z0, z1, cc, sides); }


    // The State Office Building's plaza (163 W 125th St, between Adam Clayton
    // Powell Jr Blvd and Lenox Ave): the compile left the lot between the north
    // sidewalk and the tower bare, so the client paves it and furnishes it with
    // serpentine planters, steel benches, flagpoles, lamps and a bollard line
    // (w125cbData.js PLAZA, built by w125cbKit.js).
    static unsigned int buildStateOfficePlaza(osg::Group* group, const StreetFrame& sf,
                                              float y0)
    {
        const double QUADS[2][4] = { { 199.5, 294.0, -33.5, 0.2 }, { 267.3, 294.0, -58.0, -33.3 } };
        const double FIELD[2][4] = { { 207.0, 294.0, -33.1, 0.2 }, { 267.4, 294.0, -57.8, -33.1 } };
        const double PLANTERS[3][3] = { { 218.7, 233.8, -3.3 }, { 245.7, 264.0, -3.3 }, { 273.2, 286.6, -3.3 } };
        const double WEST_PLANTER[3] = { 210.6, -28.6, -14.3 };
        const double BENCHES[5][3] = { { 219.0, 225.0, -5.6 }, { 227.0, 233.0, -5.6 }, { 246.0, 252.0, -5.6 },
                                       { 254.0, 260.0, -5.6 }, { 274.0, 280.0, -5.6 } };
        const double FLAGS[2][2] = { { 224.6, -11.2 }, { 227.8, -10.8 } };
        const double LAMPS[4][2] = { { 217.0, -27.6 }, { 256.5, -27.6 }, { 236.8, -14.0 }, { 270.5, -24.0 } };

        Batch pave, band, stone, leaf, steel, dark;
        const osg::Vec4 cPave = col(0.40f, 0.36f, 0.29f);      // buff granite pavers
        const osg::Vec4 cBand = col(0.24f, 0.24f, 0.25f);      // the dark crescent band
        const osg::Vec4 cStone = col(0.34f, 0.34f, 0.34f);     // planter walls
        const osg::Vec4 cLeaf = col(0.20f, 0.30f, 0.16f);      // clipped boxwood
        const osg::Vec4 cSteel = col(0.52f, 0.54f, 0.56f);
        const osg::Vec4 cDark = col(0.16f, 0.17f, 0.18f);

        const float top = y0 + 0.03f;
        for (int i = 0; i < 2; ++i)
            streetRect(pave, sf, QUADS[i][0], QUADS[i][1], QUADS[i][2], QUADS[i][3], top, cPave);
        for (int i = 0; i < 2; ++i)
            streetRect(band, sf, FIELD[i][0], FIELD[i][1], FIELD[i][2], FIELD[i][3], top + 0.005f, cBand);

        // the serpentine planters: alternating lobes either side of the chain
        unsigned int pieces = 0;
        for (int c = 0; c < 3; ++c)
        {
            double t0 = PLANTERS[c][0], t1 = PLANTERS[c][1], b = PLANTERS[c][2];
            int n = (int)floor((t1 - t0) / 2.6) + 1;
            for (int i = 0; i < n; ++i)
            {
                double t = t0 + (i + 0.5) * (t1 - t0) / n;
                double bb = b + ((i % 2) ? 0.85 : -0.85);
                osg::Vec2 p = sf.at(t, bb);
                boxAt(stone, p, sf.u, -0.85f, 0.85f, -0.85f, 0.85f, top, top + 0.55f, cStone);
                boxAt(leaf, p, sf.u, -0.72f, 0.72f, -0.72f, 0.72f, top + 0.55f, top + 0.95f, cLeaf);
                ++pieces;
            }
        }
        {   // the west planter chain, across the boulevard side
            double b0 = WEST_PLANTER[1], b1 = WEST_PLANTER[2];
            int n = (int)floor((b1 - b0) / 2.6) + 1;
            for (int i = 0; i < n; ++i)
            {
                double b = b0 + (i + 0.5) * (b1 - b0) / n;
                double t = WEST_PLANTER[0] + ((i % 2) ? 0.85 : -0.85);
                osg::Vec2 p = sf.at(t, b);
                boxAt(stone, p, sf.u, -0.85f, 0.85f, -0.85f, 0.85f, top, top + 0.55f, cStone);
                boxAt(leaf, p, sf.u, -0.72f, 0.72f, -0.72f, 0.72f, top + 0.55f, top + 0.95f, cLeaf);
                ++pieces;
            }
        }

        // the steel slat benches facing the street
        for (int i = 0; i < 5; ++i)
        {
            double t0 = BENCHES[i][0], t1 = BENCHES[i][1], b = BENCHES[i][2];
            osg::Vec2 c = sf.at((t0 + t1) * 0.5, b);
            float hl = (float)((t1 - t0) * 0.5);
            boxAt(steel, c, sf.u, -hl, hl, -0.32f, 0.32f, top + 0.40f, top + 0.46f, cSteel);
            for (int k = -1; k <= 1; k += 2)
                boxAt(dark, sf.at((t0 + t1) * 0.5 + k * (hl - 0.3), b), sf.u, -0.06f, 0.06f,
                      -0.28f, 0.28f, top, top + 0.40f, cDark);
            ++pieces;
        }

        // the flagpoles (their halyards' poles only, no cloth) and the lamps
        for (int i = 0; i < 2; ++i)
        {
            osg::Vec2 c = sf.at(FLAGS[i][0], FLAGS[i][1]);
            cylinderAt(steel, c, 0.09f, top, top + 13.0f, col(0.72f, 0.72f, 0.70f), 8);
            boxAt(dark, c + sf.u * 0.22f, sf.u, -0.02f, 0.02f, -0.02f, 0.02f, top, top + 13.0f, cDark);
            ++pieces;
        }
        for (int i = 0; i < 4; ++i)
        {
            osg::Vec2 c = sf.at(LAMPS[i][0], LAMPS[i][1]);
            cylinderAt(dark, c, 0.07f, top, top + 7.6f, cDark, 8);
            for (int k = -1; k <= 1; k += 2)
                boxAt(dark, c + sf.n * (k * 0.75f), sf.u, -0.12f, 0.12f, -0.42f, 0.42f,
                      top + 7.6f, top + 7.85f, cDark);
            ++pieces;
        }

        // the bollard lines: along the plaza's front (b 0.05) and down its
        // boulevard side (t 207.1), 1.55 m apart
        {
            const double step = 1.55;
            int nFront = (int)((293.4 - 207.4) / step);
            for (int i = 0; i < nFront; ++i)
            {
                osg::Vec2 p = sf.at(207.4 + (i + 0.5) * step, 0.05);
                cylinderAt(steel, p, 0.10f, top, top + 0.90f, col(0.46f, 0.47f, 0.48f), 8);
                ++pieces;
            }
            int nWest = (int)(29.0 / step);
            for (int i = 0; i < nWest; ++i)
            {
                osg::Vec2 p = sf.at(207.1, -29.0 + (i + 0.5) * step);
                cylinderAt(steel, p, 0.10f, top, top + 0.90f, col(0.46f, 0.47f, 0.48f), 8);
                ++pieces;
            }
        }

        addGeode(group, "valdrada_sob_paving", pave, 0.90f, 0.0f);
        addGeode(group, "valdrada_sob_band", band, 0.55f, 0.0f);
        addGeode(group, "valdrada_sob_planters", stone, 0.80f, 0.0f);
        addGeode(group, "valdrada_sob_boxwood", leaf, 0.95f, 0.0f);
        addGeode(group, "valdrada_sob_steel", steel, 0.40f, 0.55f);
        addGeode(group, "valdrada_sob_dark", dark, 0.55f, 0.20f);
        return pieces;
    }


    // The Studio Museum in Harlem (144 W 125th St, Adjaye Associates): the client
    // builds it with the facade kit's custom 'bid3:studio' (fk/custom/bid3.js) on
    // the lot the tile compiles as ONE record (its ring 1977.3,-2760.8 .. 2007.1,
    // -2815.0 is exactly the kit spec's four corners, h 42.4 m, 1419.75 m2). The
    // measured height is 33.3 m over 61.9 m of depth: stacked charcoal boxes with
    // deep frames, a glazed lobby under a bronze fascia, loggias cut into the
    // upper boxes and the vertical blade at the east end.
    static unsigned int buildStudio(osg::Group* group, float y0)
    {
        // the frontage: east end first, +u to the west, +n out onto 125th Street
        const double ex = 1977.3, ez = -2760.8, wx = 1957.1, wz = -2772.0;
        const double D = 61.9, H = 33.3;
        const double L = sqrt((wx - ex) * (wx - ex) + (wz - ez) * (wz - ez));
        if (L < 8.0) return 0;
        const double ux = (wx - ex) / L, uz = (wz - ez) / L;

        Frame3 f;
        f.c.set((float)ex, (float)(-ez), y0);
        f.u.set((float)ux, (float)(-uz), 0.0f);
        f.n.set((float)-uz, (float)-ux, 0.0f);
        f.n.normalize();

        Batch pc, glass, lit, dark, bronze, sign;
        const osg::Vec4 cPc = col(0.30f, 0.30f, 0.32f);       // charcoal precast
        const osg::Vec4 cSpandrel = col(0.24f, 0.24f, 0.26f);
        const osg::Vec4 cGlass = col(0.10f, 0.13f, 0.17f);
        const osg::Vec4 cLit = col(0.62f, 0.54f, 0.40f);      // the lit lobby
        const osg::Vec4 cDark = col(0.05f, 0.05f, 0.06f);     // the loggias
        const osg::Vec4 cBronze = col(0.33f, 0.26f, 0.18f);

        // the step the volume takes back at a height (its face)
        const float FACES[4] = { -9.2f, -1.2f, -3.2f, -2.6f };
        #define FACE_AT(y) ((y) < 8.0f ? FACES[0] : ((y) < 19.25f ? FACES[1] : ((y) < 25.9f ? FACES[2] : FACES[3])))

        // the stepped volume: lobby level set back 9.2 m, the boxes to 19.25, the
        // loggia level to 25.9, and the narrower top box
        box3(pc, f, 0.9f, (float)L - 0.1f, 0.0f, 8.0f, (float)-D + 0.3f, FACES[0], cPc);
        box3(pc, f, 0.9f, (float)L - 0.1f, 8.0f, 19.25f, (float)-D + 0.3f, FACES[1], cPc);
        box3(pc, f, 1.9f, 22.4f, 19.25f, 25.9f, (float)-D + 0.3f, FACES[2], cPc);
        box3(pc, f, 2.9f, 20.3f, 25.9f, (float)H, (float)(-D * 0.6), FACES[3], cPc);

        // the boxes' deep frames: a recessed face and four projecting bars
        struct FrameRect { float u0, u1, y0, y1, depth, bar; int kind; };   // kind 0 glass, 1 dark, 2 spandrel
        static const FrameRect FR[7] = {
            { 2.9f, 20.3f, 25.9f, 33.3f, 0.9f, 0.55f, 1 },   // the top box (a roof loggia)
            { 1.9f,  8.6f, 20.2f, 25.6f, 0.7f, 0.45f, 1 },   // floor 6, east part (a dark loggia)
            { 8.5f, 22.4f, 20.2f, 25.5f, 0.7f, 0.50f, 0 },   // floor 6, west part (a terrace)
            { 2.2f, 15.8f, 13.3f, 19.3f, 0.8f, 0.45f, 0 },   // floor 5 gallery box
            { 15.6f, 22.7f, 8.5f, 20.3f, 1.1f, 0.60f, 0 },   // the tall glazed box over the west end
            { 0.9f, 15.4f, 8.0f, 13.6f, 0.9f, 0.45f, 2 },    // floors 3-4: spandrel over a ribbon window
            { 15.3f, 21.0f, 0.4f, 4.5f, 0.6f, 0.35f, 1 },    // the west entrance portal
        };
        for (int i = 0; i < 7; ++i)
        {
            const FrameRect& r = FR[i];
            float fo = FACE_AT(r.y0);
            const osg::Vec4& c = (r.kind == 0) ? cGlass : ((r.kind == 1) ? cDark : cSpandrel);
            box3((r.kind == 0) ? glass : ((r.kind == 1) ? dark : pc), f,
                 r.u0, r.u1, r.y0, r.y1, fo - 0.03f, fo + 0.02f, c);
            // the four bars of the frame, standing out of the face by `depth`
            box3(pc, f, r.u0, r.u1, r.y1 - r.bar, r.y1, fo, fo + r.depth, cPc);
            box3(pc, f, r.u0, r.u1, r.y0, r.y0 + r.bar, fo, fo + r.depth, cPc);
            box3(pc, f, r.u0, r.u0 + r.bar, r.y0, r.y1, fo, fo + r.depth, cPc);
            box3(pc, f, r.u1 - r.bar, r.u1, r.y0, r.y1, fo, fo + r.depth, cPc);
        }

        // the projecting slabs between the boxes (they run out past the frames)
        static const float SLABS[5][5] = {
            { 1.3f, 23.0f, 19.25f, 20.2f, 1.00f }, { 0.9f, 15.8f, 13.1f, 13.8f, 1.05f },
            { 0.9f, 15.6f, 8.0f, 9.1f, 1.10f }, { 15.4f, 22.8f, 7.6f, 8.5f, 1.30f },
            { 2.5f, 20.6f, 25.6f, 26.0f, 1.00f } };
        for (int i = 0; i < 5; ++i)
        {
            float fo = FACE_AT(SLABS[i][2]);
            box3(pc, f, SLABS[i][0], SLABS[i][1], SLABS[i][2], SLABS[i][3],
                 fo - 0.05f, fo + SLABS[i][4], cPc);
        }

        // the lobby: lit hall, glazed wall under the bronze fascia, bronze doors
        box3(lit, f, 2.3f, 15.2f, 0.2f, 7.5f, -11.0f, -10.6f, cLit);
        box3(glass, f, 2.3f, 14.5f, 2.8f, 7.35f, -9.25f, -9.05f, cGlass);
        for (int i = 0; i <= 12; ++i)
        {
            float u = 2.3f + (float)i * (12.2f / 12.0f);
            box3(bronze, f, u - 0.04f, u + 0.04f, 2.8f, 7.35f, -9.3f, -9.05f, cBronze);
        }
        box3(bronze, f, 2.4f, 15.2f, 2.2f, 2.85f, -9.35f, -8.9f, cBronze);   // the fascia
        for (int i = 0; i < 8; ++i)
        {
            float d0 = 2.5f + (float)i * (8.5f / 8.0f), d1 = d0 + 8.5f / 8.0f;
            box3(bronze, f, d0, d0 + 0.10f, 0.0f, 2.2f, -9.35f, -9.15f, cBronze);
            box3(bronze, f, d1 - 0.10f, d1, 0.0f, 2.2f, -9.35f, -9.15f, cBronze);
            box3(glass, f, d0 + 0.10f, d1 - 0.10f, 0.25f, 2.05f, -9.3f, -9.2f, cGlass);
        }

        // the vertical blade at the east end, and the name band over the doors
        box3(pc, f, 0.2f, 1.4f, 12.7f, 19.3f, 0.42f, 0.62f, cPc);
        panel3(sign, f, 0.2f, 1.4f, 12.7f, 19.3f, 0.632f, col(0.84f, 0.82f, 0.76f));
        panel3(sign, f, 0.2f, 1.4f, 12.7f, 19.3f, 0.408f, col(0.84f, 0.82f, 0.76f), true);
        box3(pc, f, 0.43f * (float)L, 0.67f * (float)L, 2.6f, 3.2f, FACES[0], FACES[0] + 0.05f, cPc);
        #undef FACE_AT

        addGeode(group, "valdrada_studio_precast", pc, 0.82f, 0.0f);
        addGeode(group, "valdrada_studio_glass", glass, 0.16f, 0.30f);
        addGeode(group, "valdrada_studio_lobby", lit, 0.55f, 0.0f);
        addGeode(group, "valdrada_studio_dark", dark, 0.55f, 0.10f);
        addGeode(group, "valdrada_studio_bronze", bronze, 0.42f, 0.70f);
        addGeode(group, "valdrada_studio_sign", sign, 0.55f, 0.0f);
        return 1;
    }

    // The Apollo's front, ported from city/w125cKit.js apolloParts(): the
    // rusticated end piers, the three fluted Ionic pilasters, four bays of
    // second- and third-storey windows with their spandrels, the frieze and
    // modillion cornice, the balustrade, the marquee with its reader boards,
    // crest and blue tubes, and the blade sign on the first pilaster.
    static unsigned int buildApollo(osg::Group* group, const ApolloSpec& A, float y0)
    {
        const double W = sqrt((A.ex - A.wx) * (A.ex - A.wx) + (A.ez - A.wz) * (A.ez - A.wz));
        if (W < 4.0) return 0;
        const double ux = (A.ex - A.wx) / W, uz = (A.ez - A.wz) / W;

        Frame3 f;
        f.c.set((float)A.wx, (float)(-A.wz), y0);          // client (x, z) -> OSG (x, -z)
        f.u.set((float)ux, (float)(-uz), 0.0f);            // along the frontage (east)
        f.n.set((float)-uz, (float)-ux, 0.0f);             // out of the wall, toward the street
        f.n.normalize();

        Batch tc, tcD, glass, steel, dark, bronze, sign, board, tube;
        const osg::Vec4 cTc = col(0.52f, 0.50f, 0.45f), cTcD = col(0.42f, 0.40f, 0.36f);
        const osg::Vec4 cGlass = col(0.10f, 0.13f, 0.16f), cSteel = col(0.52f, 0.54f, 0.56f);
        const osg::Vec4 cDark = col(0.10f, 0.10f, 0.11f), cBronze = col(0.32f, 0.26f, 0.17f);
        const osg::Vec4 cSign = col(0.84f, 0.80f, 0.70f), cBoard = col(0.20f, 0.17f, 0.14f);
        const osg::Vec4 cTube = col(0.18f, 0.38f, 0.85f);

        const double bay = (W - 2 * A.pier - 3 * A.pil) / 4.0;
        const double bx0[4] = { A.pier, A.pier + (bay + A.pil), A.pier + 2 * (bay + A.pil),
                                A.pier + 3 * (bay + A.pil) };
        #define BOX(B, a0, a1, y0_, y1_, w0, w1, c) \
            box3(B, f, (float)(a0), (float)(a1), (float)(y0_), (float)(y1_), (float)(w0), (float)(w1), c)

        // end piers, the sill course over the marquee and the transom band
        BOX(tc, 0.0, A.pier, 0.0, A.frieze[0], 0.0, 0.34, cTc);
        BOX(tc, W - A.pier, W, 0.0, A.frieze[0], 0.0, 0.34, cTc);
        BOX(tc, 0.0, W, A.mq.y1 - 0.25, A.win2[0], 0.0, 0.30, cTc);
        BOX(tc, A.pier, W - A.pier, 3.25, A.mq.y0, 0.0, 0.26, cTc);

        // three fluted pilasters with capitals
        for (int i = 1; i <= 3; ++i)
        {
            double x0 = bx0[i] - A.pil, x1 = bx0[i];
            BOX(tc, x0, x1, A.win2[0], A.frieze[0], 0.0, 0.28, cTc);
            BOX(tc, x0 - 0.06, x1 + 0.06, A.win2[0], A.win2[0] + 0.35, 0.0, 0.34, cTc);
            BOX(tc, x0 - 0.10, x1 + 0.10, A.frieze[0] - 0.42, A.frieze[0], 0.0, 0.40, cTc);
        }

        // the four bays: windows with transoms and mullions, spandrel, lintel
        for (int i = 0; i < 4; ++i)
        {
            double x0 = bx0[i], x1 = x0 + bay;
            for (int s = 0; s < 2; ++s)
            {
                double ya = s ? A.win3[0] : A.win2[0], yb = s ? A.win3[1] : A.win2[1];
                BOX(glass, x0, x1, ya, yb, 0.02, 0.05, cGlass);
                double ty = yb - (yb - ya) * 0.3;
                BOX(tcD, x0, x1, ty - 0.05, ty + 0.05, 0.05, 0.12, cTcD);
                BOX(tcD, x0 + bay / 2 - 0.04, x0 + bay / 2 + 0.04, ya, ty, 0.05, 0.10, cTcD);
                BOX(tc, x0 - 0.05, x1 + 0.05, ya - 0.12, ya, 0.0, 0.20, cTc);
            }
            BOX(tc, x0, x1, A.span[0], A.span[1], 0.0, 0.20, cTc);
            BOX(tc, x0, x1, A.span[1] - 0.14, A.span[1], 0.0, 0.26, cTc);
            BOX(tcD, x0 + bay / 2 - 0.3, x0 + bay / 2 + 0.3, A.span[0] + 0.2, A.span[1] - 0.2,
                0.2, 0.3, cTcD);   // the shield
            BOX(tc, x0, x1, A.win3[1], A.frieze[0], 0.0, 0.22, cTc);
        }

        // frieze, cornice with modillions, balustrade
        BOX(tc, -0.05, W + 0.05, A.frieze[0], A.frieze[1], 0.0, 0.42, cTc);
        BOX(tc, -0.08, W + 0.08, A.cornice[0], A.cornice[0] + 0.30, 0.0, 0.55, cTc);
        for (double x = 0.25; x < W - 0.1; x += 0.52)
            BOX(tcD, x - 0.09, x + 0.09, A.cornice[0] + 0.30, A.cornice[0] + 0.58, 0.2, 0.82, cTcD);
        BOX(tc, -0.12, W + 0.12, A.cornice[0] + 0.58, A.cornice[1], 0.0, 0.98, cTc);
        BOX(tc, 0.0, W, A.bal[0], A.bal[0] + 0.34, 0.0, 0.50, cTc);
        BOX(tc, -0.02, W + 0.02, A.bal[1] - 0.30, A.bal[1], 0.0, 0.52, cTc);
        const double dies[5] = { A.pier / 2.0, W - A.pier / 2.0, bx0[1] - A.pil / 2.0,
                                 bx0[2] - A.pil / 2.0, bx0[3] - A.pil / 2.0 };
        for (int i = 0; i < 5; ++i)
            BOX(tc, dies[i] - 0.36, dies[i] + 0.36, A.bal[0] + 0.34, A.bal[1] - 0.30, 0.0, 0.48, cTc);

        // the ground floor: bronze and glass doors between stone jambs
        BOX(glass, A.pier, W - A.pier, 0.05, 3.25, 0.02, 0.06, cGlass);
        for (int i = 0; i <= 8; ++i)
        {
            double x = A.pier + (W - 2 * A.pier) * i / 8.0;
            BOX(bronze, x - 0.06, x + 0.06, 0.05, 3.25, 0.02, 0.12, cBronze);
        }
        BOX(bronze, A.pier, W - A.pier, 2.30, 2.42, 0.02, 0.12, cBronze);
        BOX(bronze, A.pier, W - A.pier, 0.0, 0.12, 0.02, 0.14, cBronze);

        // ---- the marquee: a stainless box on the wall, reader boards front and
        // ends, the crests, two blue tubes top and bottom
        const double mx0 = 0.25, mx1 = W - 0.25, md = A.mq.d, my0 = A.mq.y0, my1 = A.mq.y1;
        const double myc = (my0 + my1) / 2.0, mbh = 1.6;
        BOX(steel, mx0, mx1, my0, my1, 0.02, md, cSteel);
        BOX(steel, mx0 + 0.1, mx1 - 0.1, my1, my1 + 0.08, 0.3, md - 0.1, cSteel);
        panel3(board, f, (float)(mx0 + 0.15), (float)(mx1 - 0.15), (float)(myc - mbh / 2.0),
               (float)(myc + mbh / 2.0), (float)(md + 0.012), cBoard);
        // the reader boards on the two ends
        for (int e = 0; e < 2; ++e)
        {
            double a = e ? mx0 - 0.012 : mx1 + 0.012;
            osg::Vec3 p0 = f.p((float)a, (float)(myc - mbh / 2.0), 0.3f);
            osg::Vec3 p1 = f.p((float)a, (float)(myc - mbh / 2.0), (float)(md - 0.3));
            osg::Vec3 p2 = f.p((float)a, (float)(myc + mbh / 2.0), (float)(md - 0.3));
            osg::Vec3 p3 = f.p((float)a, (float)(myc + mbh / 2.0), 0.3f);
            board.face(p0, p1, p2, p3, e ? -f.u : f.u, cBoard);
        }
        // the soffit
        {
            osg::Vec3 p0 = f.p((float)(mx0 + 0.1), (float)(my0 - 0.012), 0.3f);
            osg::Vec3 p1 = f.p((float)(mx1 - 0.1), (float)(my0 - 0.012), 0.3f);
            osg::Vec3 p2 = f.p((float)(mx1 - 0.1), (float)(my0 - 0.012), (float)(md - 0.1));
            osg::Vec3 p3 = f.p((float)(mx0 + 0.1), (float)(my0 - 0.012), (float)(md - 0.1));
            sign.face(p0, p1, p2, p3, osg::Vec3(0.0f, 0.0f, -1.0f), col(0.70f, 0.66f, 0.58f));
        }
        // the blue tubes along the marquee's top and bottom edges
        for (int t = 0; t < 4; ++t)
        {
            double ty = (t < 2) ? my1 - 0.12 - 0.12 * t : my0 + 0.12 + 0.12 * (t - 2);
            barAt(tube, f.p((float)(mx0 + 0.05), (float)ty, (float)(md + 0.06)),
                  f.p((float)(mx1 - 0.05), (float)ty, (float)(md + 0.06)), 0.03f, cTube);
        }
        // the crest over the west part of the front, and the small one at the east
        {
            const double cz = md - 0.45, cw = 5.2, cxw = mx0 + 0.7 + cw / 2.0;
            BOX(steel, cxw - cw / 2.0, cxw + cw / 2.0, my1, my1 + A.mq.crest - 0.36, cz - 0.3, cz - 0.02, cSteel);
            panel3(sign, f, (float)(cxw - cw / 2.0), (float)(cxw + cw / 2.0), (float)my1,
                   (float)(my1 + A.mq.crest), (float)cz, cSign);
            panel3(sign, f, (float)(cxw - cw / 2.0), (float)(cxw + cw / 2.0), (float)my1,
                   (float)(my1 + A.mq.crest), (float)(cz - 0.32), cSign, true);
            const double cwe = 2.8, cxe = mx1 - 0.3 - cwe / 2.0;
            BOX(steel, cxe - cwe / 2.0, cxe + cwe / 2.0, my1, my1 + 0.6, cz - 0.3, cz - 0.02, cSteel);
            panel3(sign, f, (float)(cxe - cwe / 2.0), (float)(cxe + cwe / 2.0), (float)my1,
                   (float)(my1 + 0.85), (float)cz, cSign);
            panel3(sign, f, (float)(cxe - cwe / 2.0), (float)(cxe + cwe / 2.0), (float)my1,
                   (float)(my1 + 0.85), (float)(cz - 0.32), cSign, true);
        }

        // ---- the blade sign on the pilaster between the first and second bays
        {
            const double bxc = bx0[1] - A.pil / 2.0, bz0 = A.blade.off, bz1 = A.blade.off + A.blade.w;
            BOX(steel, bxc - A.blade.t / 2.0, bxc + A.blade.t / 2.0, A.blade.y0, A.blade.y1, bz0, bz1, cSteel);
            for (int e = 0; e < 2; ++e)
            {
                double a = e ? bxc + A.blade.t / 2.0 + 0.012 : bxc - A.blade.t / 2.0 - 0.012;
                osg::Vec3 p0 = f.p((float)a, (float)A.blade.y0, (float)bz0);
                osg::Vec3 p1 = f.p((float)a, (float)A.blade.y0, (float)bz1);
                osg::Vec3 p2 = f.p((float)a, (float)A.blade.y1, (float)bz1);
                osg::Vec3 p3 = f.p((float)a, (float)A.blade.y1, (float)bz0);
                sign.face(p0, p1, p2, p3, e ? f.u : -f.u, col(0.45f, 0.07f, 0.07f));
            }
            osg::Vec3 p0 = f.p((float)(bxc - A.blade.t / 2.0), (float)A.blade.y0, (float)(bz1 + 0.012));
            osg::Vec3 p1 = f.p((float)(bxc + A.blade.t / 2.0), (float)A.blade.y0, (float)(bz1 + 0.012));
            osg::Vec3 p2 = f.p((float)(bxc + A.blade.t / 2.0), (float)A.blade.y1, (float)(bz1 + 0.012));
            osg::Vec3 p3 = f.p((float)(bxc - A.blade.t / 2.0), (float)A.blade.y1, (float)(bz1 + 0.012));
            sign.face(p0, p1, p2, p3, f.n, col(0.45f, 0.07f, 0.07f));
            // the steel arms back to the wall
            for (int k = 0; k < 3; ++k)
            {
                double ay = (k == 0) ? A.blade.y0 + 0.8 : (k == 1 ? (A.blade.y0 + A.blade.y1) / 2.0
                                                                 : A.bal[0] - 0.2);
                BOX(dark, bxc - 0.07, bxc + 0.07, ay - 0.07, ay + 0.07, 0.0, bz0 + 0.05, cDark);
            }
        }

        addGeode(group, "valdrada_apollo_terracotta", tc, 0.78f, 0.0f);
        addGeode(group, "valdrada_apollo_detail", tcD, 0.82f, 0.0f);
        addGeode(group, "valdrada_apollo_glass", glass, 0.18f, 0.35f);
        addGeode(group, "valdrada_apollo_steel", steel, 0.35f, 0.60f);
        addGeode(group, "valdrada_apollo_dark", dark, 0.50f, 0.40f);
        addGeode(group, "valdrada_apollo_bronze", bronze, 0.42f, 0.75f);
        addGeode(group, "valdrada_apollo_sign", sign, 0.55f, 0.0f);
        addGeode(group, "valdrada_apollo_board", board, 0.62f, 0.0f);
        addGeode(group, "valdrada_apollo_tube", tube, 0.40f, 0.0f);
        #undef BOX
        return 1;
    }
}

osg::Group* createValdradaW125thStreet(const std::string& citySrcDir)
{
    std::string dataText;
    if (!loadText(citySrcDir + "/w125cData.js", dataText))
    {
        printValdradaDataHint(citySrcDir + "/w125cData.js (client/src/city)");
        return NULL;
    }

    // the street frame (o, u, n) and the vendors' rows
    StreetFrame sf;
    std::vector<Vendor> vendors;
    {
        size_t p = dataText.find("STREET = {");
        if (p != std::string::npos)
        {
            size_t ob = dataText.find('{', p), cb = dataText.find('}', ob);
            std::vector<double> nums;
            parseNumbers(dataText.substr(ob, cb - ob + 1), nums);
            if (nums.size() >= 6)
            {
                sf.o.set((float)nums[0], (float)(-nums[1]));
                sf.u.set((float)nums[2], (float)(-nums[3]));
                sf.n.set((float)nums[4], (float)(-nums[5]));
            }
        }
        p = dataText.find("VENDORS = [");
        if (p != std::string::npos)
        {
            // the block's comments carry measurements ("t -39.8, -32.9 ...");
            // drop them before reading the [t, b, facing, kind] rows
            std::string block = sliceBlock(dataText, dataText.find('[', p));
            std::string clean;
            for (size_t i = 0; i < block.size(); ++i)
            {
                if (block[i] == '/' && i + 1 < block.size() && block[i + 1] == '/')
                {
                    while (i < block.size() && block[i] != '\n') ++i;
                    clean += '\n'; continue;
                }
                clean += block[i];
            }
            std::vector<double> nums;
            parseNumbers(clean, nums);
            for (size_t i = 0; i + 3 < nums.size(); i += 4)
            {
                Vendor v;
                v.t = (float)nums[i]; v.b = (float)nums[i + 1];
                v.facing = (int)nums[i + 2]; v.kind = (int)nums[i + 3];
                if (v.kind < 0 || v.kind > 2) continue;
                vendors.push_back(v);
            }
        }
    }

    ApolloSpec A = defaultApolloSpec();
    const float groundY = 3.52f;      // the measured pavement (w125cData.js APOLLO.walk note)

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_w125_street");
    unsigned int nApollo = buildApollo(group.get(), A, groundY);
    unsigned int nStudio = buildStudio(group.get(), groundY);
    unsigned int nPlaza = buildStateOfficePlaza(group.get(), sf, groundY);
    unsigned int nVendors = buildVendors(group.get(), sf, vendors, groundY);
    if (!nApollo && !nPlaza && !nVendors) return NULL;

    OSG_NOTICE << "[Valdrada] W 125th St: Apollo front = " << nApollo
               << ", Studio Museum = " << nStudio
               << ", State Office plaza pieces = " << nPlaza
               << ", vendors = " << nVendors << std::endl;
    return group.release();
}
