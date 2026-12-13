#include "valdrada_w125w.h"
#include "valdrada_kit.h"
#include <osg/Geode>
#include <osg/Notify>
#include <cmath>
#include <vector>

namespace
{
    using namespace valdrada;

    static osg::Vec2 toOsg(double x, double z)
    { return osg::Vec2((float)x, (float)(-z)); }

    // Dinosaur Bar-B-Que, 700 W 125th St (client w125wData.js DINO): the compiled
    // ring, 8.1 m to the eave and a 0.9 m parapet.
    static const double DINO[5][2] = { { 853.6, -3852.6 }, { 837.2, -3861.6 }, { 871.2, -3910.0 },
                                       { 885.3, -3889.5 }, { 883.8, -3887.7 } };

    // Riverside Drive Viaduct (client RSD): a straight 466.79 m viaduct from A to
    // B, 26 m of deck 19.5 m over the ground, ribs at -10..10 across and columns
    // at +-12.6.
    static const double RSD_A[2] = { 850.0, -3762.7 }, RSD_B[2] = { 1077.5, -4170.3 };
    static const float RSD_DECK = 19.5f, RSD_W = 26.0f;

    static const float GROUND = 3.52f;

    static unsigned int buildDino(Batch& brick, Batch& stone, Batch& dark)
    {
        std::vector<osg::Vec2> ring;
        for (int i = 0; i < 5; ++i) ring.push_back(toOsg(DINO[i][0], DINO[i][1]));
        osg::Vec2 ctr(0.0f, 0.0f);
        for (size_t i = 0; i < ring.size(); ++i) ctr += ring[i];
        ctr /= (float)ring.size();

        const float eave = 8.1f, parapet = 0.9f;
        for (size_t i = 0; i < ring.size(); ++i)
        {
            const osg::Vec2& a = ring[i];
            const osg::Vec2& b = ring[(i + 1) % ring.size()];
            osg::Vec2 e = b - a; float len = e.length();
            if (len < 1e-3f) continue;
            osg::Vec2 u = e / len, n(u.y(), -u.x());
            osg::Vec2 mid = (a + b) * 0.5f;
            if ((mid - ctr) * n < 0.0f) n = -n;
            // the brick wall, its stone base and the parapet band on top
            boxAt(brick, mid, u, -len * 0.5f, len * 0.5f, -0.35f, 0.05f, GROUND, GROUND + eave,
                  col(0.62f, 0.26f, 0.18f));
            boxAt(stone, mid, u, -len * 0.5f, len * 0.5f, -0.40f, 0.08f, GROUND, GROUND + 1.1f,
                  col(0.50f, 0.47f, 0.41f));
            boxAt(dark, mid, u, -len * 0.5f, len * 0.5f, -0.38f, 0.10f, GROUND + eave,
                  GROUND + eave + parapet, col(0.32f, 0.18f, 0.14f));
            // the industrial windows: two bands of dark glass
            for (int band = 0; band < 2; ++band)
            {
                float z0 = GROUND + 2.4f + band * 3.1f;
                boxAt(dark, mid, u, -len * 0.5f + 0.6f, len * 0.5f - 0.6f, 0.05f, 0.08f,
                      z0, z0 + 1.9f, col(0.12f, 0.14f, 0.16f));
            }
        }
        boxAt(dark, ctr, osg::Vec2(1.0f, 0.0f), -12.0f, 12.0f, -12.0f, 12.0f,
              GROUND + eave, GROUND + eave + 0.35f, col(0.20f, 0.20f, 0.21f));
        return 1;
    }

    static unsigned int buildRiversideViaduct(Batch& steel, Batch& stone, Batch& dark)
    {
        osg::Vec2 a = toOsg(RSD_A[0], RSD_A[1]), b = toOsg(RSD_B[0], RSD_B[1]);
        osg::Vec2 e = b - a; float L = e.length();
        if (L < 10.0f) return 0;
        e /= L;
        osg::Vec2 n(e.y(), -e.x());
        const float deck = GROUND + RSD_DECK;

        // the deck itself: a slab 26 m wide with its kerbs
        boxAt(steel, (a + b) * 0.5f, e, -L * 0.5f, L * 0.5f, -RSD_W * 0.5f, RSD_W * 0.5f,
              deck, deck + 0.8f, col(0.42f, 0.42f, 0.43f));
        for (int side = -1; side <= 1; side += 2)
        {
            boxAt(stone, (a + b) * 0.5f + n * (side * (RSD_W * 0.5f - 0.3f)), e,
                  -L * 0.5f, L * 0.5f, -0.30f, 0.30f, deck + 0.8f, deck + 1.6f,
                  col(0.55f, 0.52f, 0.46f));
            // the steel railing above the kerb
            boxAt(dark, (a + b) * 0.5f + n * (side * (RSD_W * 0.5f - 0.3f)), e,
                  -L * 0.5f, L * 0.5f, -0.06f, 0.06f, deck + 1.6f, deck + 2.5f,
                  col(0.18f, 0.19f, 0.20f));
        }

        // the ribs under the deck and the columns down to the street
        const float ribs[5] = { -10.0f, -5.0f, 0.0f, 5.0f, 10.0f };
        for (int i = 0; i < 5; ++i)
        {
            osg::Vec2 off = n * ribs[i];
            boxAt(steel, (a + b) * 0.5f + off, e, -L * 0.5f, L * 0.5f, -0.45f, 0.45f,
                  deck - 1.1f, deck, col(0.36f, 0.36f, 0.37f));
        }
        // a bent every 24 m: two columns and the cap beam they carry
        for (float t = 12.0f; t < L - 8.0f; t += 24.0f)
        {
            osg::Vec2 p = a + e * t;
            for (int side = -1; side <= 1; side += 2)
            {
                osg::Vec2 c = p + n * (side * 12.6f);
                cylinderAt(stone, c, 0.85f, GROUND, deck - 1.1f, col(0.52f, 0.49f, 0.44f), 12);
                boxAt(stone, c, e, -1.0f, 1.0f, -1.0f, 1.0f, GROUND, GROUND + 1.2f,
                      col(0.48f, 0.45f, 0.40f));
            }
            boxAt(steel, p, e, -0.6f, 0.6f, -13.4f, 13.4f, deck - 1.1f, deck - 0.3f,
                  col(0.36f, 0.36f, 0.37f));
        }
        return 1;
    }
}

osg::Group* createValdradaW125West()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_w125_west");

    Batch brick, stone, dark, steel;
    unsigned int n = buildDino(brick, stone, dark);
    n += buildRiversideViaduct(steel, stone, dark);

    addGeode(group.get(), "valdrada_w125w_brick", brick, 0.85f, 0.0f);
    addGeode(group.get(), "valdrada_w125w_stone", stone, 0.80f, 0.0f);
    addGeode(group.get(), "valdrada_w125w_dark", dark, 0.50f, 0.40f);
    addGeode(group.get(), "valdrada_w125w_steel", steel, 0.45f, 0.55f);

    OSG_NOTICE << "[Valdrada] W 125th west: Dinosaur BBQ + Riverside viaduct ("
               << n << " pieces)" << std::endl;
    return group.release();
}
