#include "valdrada_ads.h"
#include "valdrada_kit.h"
#include <readerwriter/Ctl1BuildingFilter.h>
#include <pipeline/Drawer2D.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Notify>
#include <osg/io_utils>
#include <osgDB/WriteFile>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace
{
    using namespace valdrada;

    // ---------------------------------------------------------------- the atlas
    // Sixteen invented wordmarks (client: city/billboards.js, adArt.js). No real
    // brand, logo or slogan appears here.
    struct AdStyle
    {
        const char* brand;
        const char* copy;
        osg::Vec4 bg0, bg1, ink;
        int look;      // 0: poster, 1: screen (scanlines and a ticker)
    };

    static osg::Vec4 rgb(int r, int g, int b)
    { return osg::Vec4(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f); }

    static const AdStyle ADS[16] = {
        { "VERIDIAN",   "COLD. ALWAYS.",        rgb(15, 107, 58),  rgb(6, 40, 22),   rgb(242, 255, 232), 0 },
        { "HALCYON",    "NOW PLAYING",          rgb(26, 16, 48),   rgb(8, 5, 16),    rgb(255, 217, 74),  0 },
        { "KESTREL",    "NONSTOP DAILY",        rgb(14, 47, 110),  rgb(4, 12, 30),   rgb(255, 255, 255), 0 },
        { "OBSIDIA",    "SEE FURTHER",          rgb(16, 16, 20),   rgb(4, 4, 6),     rgb(74, 217, 255),  1 },
        { "MERIDIA",    "MADE TO LAST",         rgb(43, 33, 24),   rgb(16, 12, 8),   rgb(232, 216, 176), 0 },
        { "CINDERPEAK", "RUN THE GRID",         rgb(176, 33, 15),  rgb(60, 8, 2),    rgb(255, 242, 216), 0 },
        { "AURELIA",    "THE QUIET HOUR",       rgb(240, 230, 216), rgb(190, 175, 155), rgb(42, 33, 24), 0 },
        { "NIMBUS",     "EVERY 4 MINUTES",      rgb(15, 90, 114),  rgb(4, 30, 40),   rgb(234, 255, 255), 1 },
        { "SABLEWOOD",  "OPENS THIS FALL",      rgb(58, 15, 30),   rgb(18, 4, 10),   rgb(246, 216, 168), 0 },
        { "LUMENCO",    "BUILT FOR THE DARK",   rgb(20, 26, 48),   rgb(6, 8, 16),    rgb(138, 180, 255), 1 },
        { "TOPAZ LINE", "MORE ROOM. MORE SKY.", rgb(122, 15, 168), rgb(36, 4, 50),   rgb(255, 255, 255), 0 },
        { "ELDERGLASS", "TASTE THE SEASON",     rgb(138, 58, 15),  rgb(48, 18, 4),   rgb(255, 233, 192), 0 },
        { "QUARRY & CO", "MILE AFTER MILE",     rgb(28, 42, 28),   rgb(8, 14, 8),    rgb(220, 240, 192), 0 },
        { "PALEBLUE",   "NEW SMALL BATCH",      rgb(223, 232, 240), rgb(170, 185, 200), rgb(30, 42, 58), 0 },
        { "VANTA",      "TIME, KEPT",           rgb(24, 24, 28),   rgb(6, 6, 8),     rgb(200, 204, 212), 1 },
        { "STILLWATER", "FINAL WEEKS",          rgb(11, 36, 56),   rgb(3, 10, 18),   rgb(159, 232, 255), 0 }
    };
    static const int ATLAS = 2048, CELL = 512, GRID = 4;

    static osg::Vec4f vec4f(const osg::Vec4& c)
    { return osg::Vec4f(c[0], c[1], c[2], c[3]); }

    static void textFit(osgVerse::Drawer2D* d, float cx, float baseline, float maxWidth,
                        float maxSize, const std::string& text, const osg::Vec4& color)
    {
        osg::Vec4 bb = d->getUtf8TextBoundingBox(text, 100.0f, "sans");
        float w = bb.z(); if (w < 1.0f) return;
        float size = osg::minimum(maxSize, 100.0f * maxWidth / w);
        bb = d->getUtf8TextBoundingBox(text, size, "sans");
        d->drawUtf8Text(osg::Vec2f(cx - bb.x() - bb.z() * 0.5f, baseline), size, text, "sans",
                        osgVerse::Drawer2D::StyleData(vec4f(color), true));
    }

    static void paintCell(osgVerse::Drawer2D* d, int cellIndex)
    {
        const AdStyle& ad = ADS[cellIndex];
        const float x0 = (float)((cellIndex % GRID) * CELL);
        const float y0 = (float)((cellIndex / GRID) * CELL);
        const float x1 = x0 + CELL, y1 = y0 + CELL;

        // the field: a vertical gradient from the brand's colour
        std::map<float, osg::Vec4f> field;
        field[0.0f] = vec4f(ad.bg0);
        field[1.0f] = vec4f(ad.bg1);
        d->drawRectangle(osg::Vec4f(x0, y0, CELL, CELL), 0.0f, 0.0f,
                         osgVerse::Drawer2D::StyleData(osg::Vec2f(x0, y0), osg::Vec2f(x0, y1),
                                                       field, true));
        // a glow behind the wordmark
        std::map<float, osg::Vec4f> glow;
        glow[0.0f] = osg::Vec4f(ad.ink[0], ad.ink[1], ad.ink[2], 0.15f);
        glow[1.0f] = osg::Vec4f(ad.ink[0], ad.ink[1], ad.ink[2], 0.0f);
        d->drawCircle(osg::Vec2f(x0 + CELL * 0.5f, y0 + CELL * 0.42f), CELL * 0.46f, CELL * 0.46f,
                      osgVerse::Drawer2D::StyleData(osg::Vec2f(x0 + CELL * 0.5f, y0 + CELL * 0.42f),
                                                    CELL * 0.05f, osg::Vec2f(x0 + CELL * 0.5f, y0 + CELL * 0.42f),
                                                    CELL * 0.46f, glow, true));
        // a low band for the copy to sit on
        d->drawRectangle(osg::Vec4f(x0, y0 + CELL * 0.62f, CELL, CELL * 0.38f), 0.0f, 0.0f,
                         osgVerse::Drawer2D::StyleData(osg::Vec4f(0.0f, 0.0f, 0.0f, 0.18f), true));

        // the wordmark, the rule, the copy, the footer
        textFit(d, x0 + CELL * 0.5f, y0 + CELL * 0.40f, CELL * 0.80f, CELL * 0.26f, ad.brand, ad.ink);
        d->setStrokeOption(osgVerse::Drawer2D::WIDTH, 3.0);
        d->drawLine(osg::Vec2f(x0 + CELL * 0.25f, y0 + CELL * 0.47f),
                    osg::Vec2f(x0 + CELL * 0.75f, y0 + CELL * 0.47f),
                    osgVerse::Drawer2D::StyleData(osg::Vec4f(ad.ink[0], ad.ink[1], ad.ink[2], 0.65f), false));
        textFit(d, x0 + CELL * 0.5f, y0 + CELL * 0.57f, CELL * 0.72f, CELL * 0.075f, ad.copy, ad.ink);
        textFit(d, x0 + CELL * 0.5f, y0 + CELL * 0.95f, CELL * 0.5f, CELL * 0.045f,
                "TIMES SQUARE", osg::Vec4(ad.ink[0], ad.ink[1], ad.ink[2], 0.55f));

        if (ad.look == 1)
        {
            // a screen: scanlines over the field and a ticker along the bottom
            for (float y = y0; y < y0 + CELL * 0.72f; y += 6.0f)
            {
                d->setStrokeOption(osgVerse::Drawer2D::WIDTH, 1.0);
                d->drawLine(osg::Vec2f(x0, y), osg::Vec2f(x1, y),
                            osgVerse::Drawer2D::StyleData(osg::Vec4f(0.0f, 0.0f, 0.0f, 0.10f), false));
            }
            d->drawRectangle(osg::Vec4f(x0, y0 + CELL * 0.80f, CELL, CELL * 0.075f), 0.0f, 0.0f,
                             osgVerse::Drawer2D::StyleData(vec4f(ad.ink), true));
            textFit(d, x0 + CELL * 0.5f, y0 + CELL * 0.858f, CELL * 0.7f, CELL * 0.045f,
                    ad.copy, osg::Vec4(ad.bg1[0], ad.bg1[1], ad.bg1[2], 1.0f));
        }
    }

    static osg::Image* buildAtlas(const std::string& fontFile, const std::string& dumpFile)
    {
        osg::ref_ptr<osgVerse::Drawer2D> drawer = new osgVerse::Drawer2D;
        drawer->allocateImage(ATLAS, ATLAS, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        if (!drawer->start(false))
        {
            OSG_WARN << "[Valdrada] billboards: cannot start the 2D drawer" << std::endl;
            return NULL;
        }
        if (!fontFile.empty() && !drawer->loadFont("sans", fontFile))
            OSG_WARN << "[Valdrada] billboards: no font at " << fontFile
                     << ", the atlas will be blank" << std::endl;
        drawer->fillBackground(osg::Vec4f(0.04f, 0.04f, 0.05f, 1.0f));
        for (int i = 0; i < 16; ++i) paintCell(drawer.get(), i);
        drawer->finish();

        // ThorVG's canvas is top-down while osg::Image stores its rows bottom-up
        {
            unsigned char* pixels = drawer->data();
            const size_t rowBytes = (size_t)ATLAS * 4;
            std::vector<unsigned char> tmp(rowBytes);
            for (int y = 0; y < ATLAS / 2; ++y)
            {
                unsigned char* a = pixels + (size_t)y * rowBytes;
                unsigned char* b = pixels + (size_t)(ATLAS - 1 - y) * rowBytes;
                memcpy(tmp.data(), a, rowBytes);
                memcpy(a, b, rowBytes);
                memcpy(b, tmp.data(), rowBytes);
            }
        }

        if (!dumpFile.empty())
        {
            osg::ref_ptr<osg::Image> copy = new osg::Image(*drawer, osg::CopyOp::DEEP_COPY_IMAGES);
            if (osgDB::writeImageFile(*copy, dumpFile))
                OSG_NOTICE << "[Valdrada] billboards: atlas written to " << dumpFile << std::endl;
        }
        return drawer.release();
    }

    // ---------------------------------------------------------------- the panels
    // shared/geo.js project() gives (x east, z south); the scene stores north in
    // +y, so the second component is negated here.
    static osg::Vec2 project(double lon, double lat)
    {
        const double LAT0 = 40.7831, LON0 = -73.9712;
        const double mLat = 111132.0, mLon = 111320.0 * cos(LAT0 * osg::PI / 180.0);
        return osg::Vec2((float)((lon - LON0) * mLon), (float)((lat - LAT0) * mLat));
    }

    struct Panel
    {
        osg::Vec2 a, b;     // the frontage edge, left to right seen from outside
        float y0, y1;       // world heights of the panel
        float area;
        int cell;
    };

    static osg::Vec2 closestOnAxis(const osg::Vec2& p, const osg::Vec2& a, const osg::Vec2& b,
                                   osg::Vec2* dir = NULL)
    {
        osg::Vec2 ab = b - a; float l2 = ab.length2();
        float t = (l2 > 1e-6f) ? osg::clampBetween(((p - a) * ab) / l2, 0.0f, 1.0f) : 0.0f;
        if (dir) *dir = (l2 > 1e-6f) ? ab / sqrtf(l2) : osg::Vec2(1.0f, 0.0f);
        return a + ab * t;
    }

    // A geode carrying the atlas as diffuse (unit 0) and emissive (unit 5) map.
    static void addAtlasGeode(osg::Group* group, const std::string& name, Batch& batch,
                              osg::Texture2D* tex, float roughness)
    {
        osg::Geometry* geom = batch.finish();
        if (!geom) return;
        osg::Geode* geode = new osg::Geode;
        geode->setName(name);
        geode->addDrawable(geom);
        osg::StateSet* ss = geode->getOrCreateStateSet();
        // diffuse only: the app renders a fixed daytime preset, and a board
        // that also fed the emission buffer read as a light box at noon. When a
        // night mode lands, unit 5 takes a dimmed copy of the atlas.
        ss->setTextureAttributeAndModes(0, tex, osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(3, makeMaterialTexture(roughness, 0.0f), osg::StateAttribute::ON);
        osgVerse::Pipeline::setPipelineMask(*geode, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK,
            osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
        group->addChild(geode);
    }
}

osg::Image* valdradaAdsImage(const std::string& fontFile)
{
    static osg::ref_ptr<osg::Image> s_atlas;
    static std::string s_font;
    if (!s_atlas.valid() || s_font != fontFile)
    {
        s_atlas = buildAtlas(fontFile, std::string());
        s_font = fontFile;
    }
    return s_atlas.get();
}

osg::Group* createValdradaBillboards(const std::string& fontFile, const std::string& dumpFile,
                                     int maxPanels)
{
    if (maxPanels <= 0) return NULL;
    const std::vector<osgVerse::Ctl1BuildingInfo>& recs =
        osgVerse::Ctl1BuildingCollector::getBuildings();
    if (recs.empty())
    {
        OSG_INFO << "[Valdrada] billboards: no building records collected yet" << std::endl;
        return NULL;
    }

    // the square's axis (client: billboards.js TSQ_A / TSQ_B, the two ends of
    // the bowtie); panels are hung on the faces that look onto it
    const osg::Vec2 A = project(-73.98640, 40.75650), B = project(-73.98505, 40.75905);
    const float AXIS = 150.0f;      // how far from the axis a frontage may stand
    const float MIN_H = 26.0f;      // only real towers carry the big boards

    std::vector<Panel> panels;
    for (size_t i = 0; i < recs.size(); ++i)
    {
        const osgVerse::Ctl1BuildingInfo& r = recs[i];
        if (r.height < MIN_H || r.ring.size() < 3) continue;
        for (size_t k = 0; k < r.ring.size(); ++k)
        {
            const osg::Vec2& p = r.ring[k];
            const osg::Vec2& q = r.ring[(k + 1) % r.ring.size()];
            osg::Vec2 e = q - p; float len = e.length();
            if (len < 14.0f || len > 90.0f) continue;
            osg::Vec2 n(e.y() / len, -e.x() / len);       // outward for the CCW ring
            osg::Vec2 mid = (p + q) * 0.5f;
            osg::Vec2 onAxis = closestOnAxis(mid, A, B);
            osg::Vec2 toAxis = onAxis - mid;
            float dist = toAxis.length();
            if (dist > AXIS || dist < 4.0f) continue;
            if ((toAxis * n) / dist < 0.45f) continue;    // must face the square

            Panel pn; pn.a = p; pn.b = q; pn.cell = 0;
            float w = osg::minimum(len * 0.86f, 30.0f);
            // the atlas cells are square posters: keep the board near 4:3 so the
            // artwork is not stretched
            float h = osg::minimum(osg::minimum(w * 0.75f, r.height - 12.0f), 24.0f);
            if (h < 6.0f) continue;
            pn.y0 = r.baseY + 9.0f; pn.y1 = pn.y0 + h;
            // keep the panel centred on the edge
            osg::Vec2 c = mid, u = e / len;
            pn.a = c - u * (w * 0.5f); pn.b = c + u * (w * 0.5f);
            pn.area = w * h;
            panels.push_back(pn);
        }
    }
    OSG_INFO << "[Valdrada] billboards: " << recs.size() << " collected buildings, "
             << panels.size() << " faces look onto the square" << std::endl;
    if (panels.empty()) return NULL;

    std::sort(panels.begin(), panels.end(),
              [](const Panel& a, const Panel& b) { return a.area > b.area; });
    if ((int)panels.size() > maxPanels) panels.resize(maxPanels);
    for (size_t i = 0; i < panels.size(); ++i) panels[i].cell = (int)(i % 16);

    osg::ref_ptr<osg::Image> atlas = valdradaAdsImage(fontFile);
    if (!atlas.valid()) return NULL;
    if (!dumpFile.empty()) osgDB::writeImageFile(*atlas, dumpFile);
    osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(atlas.get());
    tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR_MIPMAP_LINEAR);
    tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
    tex->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
    tex->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);
    tex->setResizeNonPowerOfTwoHint(false);

    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("valdrada_billboards");
    Batch ads, frames;
    for (size_t i = 0; i < panels.size(); ++i)
    {
        const Panel& p = panels[i];
        osg::Vec2 edge = p.b - p.a; float len = edge.length();
        if (len < 1.0f) continue;
        osg::Vec2 u = edge / len, n(edge.y() / len, -edge.x() / len);
        // the panel stands proud of the wall on a shallow dark box so it reads
        // as a mounted board from the street
        const float TP = 0.75f;
        osg::Vec3 fn(n.x(), n.y(), 0.0f), fu(u.x(), u.y(), 0.0f);
        osg::Vec3 pa = osg::Vec3(p.a, p.y0), pb = osg::Vec3(p.b, p.y0);
        osg::Vec3 pc = osg::Vec3(p.b, p.y1), pd = osg::Vec3(p.a, p.y1);
        const osg::Vec4 cSide = col(0.10f, 0.10f, 0.11f), cEdge = col(0.08f, 0.08f, 0.09f);
        frames.face(pa, pa + fn * TP, pd + fn * TP, pd, -fu, cEdge);          // left return
        frames.face(pb, pb + fn * TP, pc + fn * TP, pc, fu, cEdge);           // right return
        frames.face(pa, pb, pb + fn * TP, pa + fn * TP, osg::Vec3(0.0f, 0.0f, -1.0f), cSide);
        frames.face(pd, pc, pc + fn * TP, pd + fn * TP, osg::Vec3(0.0f, 0.0f, 1.0f), cSide);

        // the cell of the atlas
        int col = p.cell % GRID, row = p.cell / GRID;
        float u0 = (float)col / GRID, u1 = (float)(col + 1) / GRID;
        float v1 = 1.0f - (float)row / GRID;            // OSG images are bottom-up
        float v0 = 1.0f - (float)(row + 1) / GRID;
        osg::Vec3 off = fn * TP;
        ads.quadUV(pa + off, pb + off, pc + off, pd + off,
                   osg::Vec2(u0, v0), osg::Vec2(u1, v0), osg::Vec2(u1, v1), osg::Vec2(u0, v1),
                   fn, osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }
    addAtlasGeode(group.get(), "valdrada_billboard_ads", ads, tex.get(), 0.72f);
    addGeode(group.get(), "valdrada_billboard_frames", frames, 0.55f, 0.25f);

    OSG_NOTICE << "[Valdrada] billboards: " << panels.size() << " panels on "
               << recs.size() << " collected buildings, atlas " << ATLAS << " px, font "
               << (fontFile.empty() ? "none" : fontFile) << std::endl;
    return group.release();
}
