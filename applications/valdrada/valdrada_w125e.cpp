#include "valdrada_w125e.h"
#include "valdrada_kit.h"
#include <osg/Geode>
#include <osg/Notify>
#include <cmath>
#include <vector>

namespace
{
    using namespace valdrada;

    // client (x east, z south) -> scene (x east, y north)
    static osg::Vec2 toOsg(double x, double z)
    { return osg::Vec2((float)x, (float)(-z)); }

    // The 1897 station house (client w125eData.js STATION, way 814296538): its
    // measured ring under the viaduct, 125th to 126th Street.
    static const double STATION[5][2] = { { 2755.55, -2502.69 }, { 2726.03, -2449.97 },
                                          { 2718.20, -2454.34 }, { 2710.37, -2458.70 },
                                          { 2739.90, -2511.42 } };

    // 125th St (4/5/6) at Lexington Avenue: the four corner stairs and the elevator
    static const double LEX[4][2] = { { 2850.44, -2389.67 }, { 2868.01, -2379.30 },
                                      { 2846.36, -2342.28 }, { 2829.34, -2352.76 } };
    static const double LEX_ELEV[2] = { 2864.59, -2368.63 };

    static const float GROUND = 3.52f;      // the 125th Street sidewalk

    // A ring of walls: for each edge a box from the ground to `h`, thickness
    // `t` inside the ring, plus the faces' outward normal.
    static void ringWalls(Batch& B, const std::vector<osg::Vec2>& ring, float y, float h, float t,
                          const osg::Vec4& c)
    {
        osg::Vec2 ctr(0.0f, 0.0f);
        for (size_t i = 0; i < ring.size(); ++i) ctr += ring[i];
        ctr /= (float)ring.size();
        for (size_t i = 0; i < ring.size(); ++i)
        {
            const osg::Vec2& a = ring[i];
            const osg::Vec2& b = ring[(i + 1) % ring.size()];
            osg::Vec2 e = b - a; float len = e.length();
            if (len < 1e-3f) continue;
            osg::Vec2 u = e / len, n(u.y(), -u.x());
            osg::Vec2 mid = (a + b) * 0.5f;
            if ((mid - ctr) * n < 0.0f) n = -n;
            // the wall's inner face on the ring, its thickness outward
            osg::Vec2 c2 = mid + n * (t * 0.5f);
            boxAt(B, c2, u, -len * 0.5f, len * 0.5f, -t * 0.5f, t * 0.5f, y, y + h, c);
        }
    }

    // The station house: brick walls, a gabled roof whose ridge runs along the
    // long axis, and a stone base course.
    static unsigned int buildStationHouse(Batch& brick, Batch& stone, Batch& dark)
    {
        std::vector<osg::Vec2> ring;
        for (int i = 0; i < 5; ++i) ring.push_back(toOsg(STATION[i][0], STATION[i][1]));

        // the long axis is ring[0] -> ring[1]
        osg::Vec2 e = ring[1] - ring[0]; float L = e.length(); e /= L;
        osg::Vec2 n(e.y(), -e.x());
        osg::Vec2 ctr(0.0f, 0.0f);
        for (size_t i = 0; i < ring.size(); ++i) ctr += ring[i];
        ctr /= (float)ring.size();

        const float H = 7.5f, ridge = 3.6f;
        ringWalls(brick, ring, GROUND, H, 0.7f, col(0.52f, 0.34f, 0.26f));
        boxAt(stone, ctr, e, -L * 0.5f - 0.4f, L * 0.5f + 0.4f, -5.2f, 5.2f,
              GROUND, GROUND + 0.8f, col(0.55f, 0.52f, 0.46f));

        // the gable: two sloping quads from the eave to the ridge
        float halfW = 5.2f;
        osg::Vec3 r0(ctr + e * (-L * 0.5f - 0.4f), GROUND + H + ridge);
        osg::Vec3 r1(ctr + e * (L * 0.5f + 0.4f), GROUND + H + ridge);
        osg::Vec3 e0(ctr + e * (-L * 0.5f - 0.4f) - n * halfW, GROUND + H);
        osg::Vec3 e1(ctr + e * (L * 0.5f + 0.4f) - n * halfW, GROUND + H);
        osg::Vec3 e2(ctr + e * (-L * 0.5f - 0.4f) + n * halfW, GROUND + H);
        osg::Vec3 e3(ctr + e * (L * 0.5f + 0.4f) + n * halfW, GROUND + H);
        osg::Vec3 up(osg::Vec3(n.x(), n.y(), 0.0f) * -1.0f);
        brick.face(e0, e1, r1, r0, osg::Vec3(-n.x(), -n.y(), 0.55f), col(0.30f, 0.30f, 0.32f));
        brick.face(e2, e3, r1, r0, osg::Vec3(n.x(), n.y(), 0.55f), col(0.30f, 0.30f, 0.32f));
        (void)up;

        // the platform lights under the viaduct: a row of dark boxes on the eave
        for (float t = -L * 0.45f; t <= L * 0.45f; t += 3.2f)
        {
            osg::Vec2 p = ctr + e * t - n * (halfW - 0.2f);
            boxAt(dark, p, e, -0.35f, 0.35f, -0.35f, 0.35f, GROUND + H, GROUND + H + 0.5f,
                  col(0.10f, 0.10f, 0.11f));
        }
        return 1;
    }

    // A Lexington Avenue stair canopy (client tsqKit subwayEntrance): four posts,
    // a deep fascia with the station's name, glass screens on three sides.
    static unsigned int buildSubwayEntrance(Batch& dark, Batch& glass, Batch& sign,
                                            const osg::Vec2& c, float ux, float uy)
    {
        const float W = 2.6f, L = 4.6f, H = 2.9f, y = GROUND;
        osg::Vec2 u(ux, uy); u.normalize();
        osg::Vec2 b(u.y(), -u.x());
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
            {
                osg::Vec2 p = c + u * (sx * W * 0.5f) + b * (sz * L * 0.5f);
                boxAt(dark, p, u, -0.07f, 0.07f, -0.07f, 0.07f, y, y + H, col(0.12f, 0.12f, 0.13f));
            }
        // the canopy and its fascia
        boxAt(dark, c, u, -W * 0.5f - 0.25f, W * 0.5f + 0.25f, -L * 0.5f - 0.25f, L * 0.5f + 0.25f,
              y + H, y + H + 0.55f, col(0.10f, 0.10f, 0.11f));
        boxAt(sign, c, u, -W * 0.5f - 0.22f, W * 0.5f + 0.22f, L * 0.5f + 0.22f, L * 0.5f + 0.26f,
              y + H + 0.02f, y + H + 0.48f, col(0.82f, 0.80f, 0.72f));
        // the glass screens on the two long sides and the back
        for (int sz = -1; sz <= 1; sz += 2)
            boxAt(glass, c + b * (sz * L * 0.48f), u, -W * 0.5f + 0.1f, W * 0.5f - 0.1f,
                  -0.03f, 0.03f, y + 0.1f, y + H - 0.1f, col(0.55f, 0.62f, 0.66f));
        boxAt(glass, c - u * (W * 0.48f), b, -L * 0.5f + 0.1f, L * 0.5f - 0.1f,
              -0.03f, 0.03f, y + 0.1f, y + H - 0.1f, col(0.55f, 0.62f, 0.66f));
        return 1;
    }
}

osg::Group* createValdradaW125East()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_w125_east");

    Batch brick, stone, dark, glass, sign;
    unsigned int n = buildStationHouse(brick, stone, dark);
    for (int i = 0; i < 4; ++i)
    {
        // the stairs face the crossroads: alternate the heading so the openings
        // look onto 125th and onto Lexington
        float ux = (i & 1) ? 0.0f : 1.0f, uy = (i & 1) ? 1.0f : 0.0f;
        n += buildSubwayEntrance(dark, glass, sign, toOsg(LEX[i][0], LEX[i][1]), ux, uy);
    }

    addGeode(group.get(), "valdrada_w125e_brick", brick, 0.85f, 0.0f);
    addGeode(group.get(), "valdrada_w125e_stone", stone, 0.80f, 0.0f);
    addGeode(group.get(), "valdrada_w125e_dark", dark, 0.45f, 0.60f);
    addGeode(group.get(), "valdrada_w125e_glass", glass, 0.15f, 0.20f);
    addGeode(group.get(), "valdrada_w125e_sign", sign, 0.55f, 0.0f);

    OSG_NOTICE << "[Valdrada] W 125th east: station house + " << 4
               << " Lexington Ave entrances (" << n << " pieces)" << std::endl;
    return group.release();
}
