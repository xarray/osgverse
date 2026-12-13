#include <readerwriter/Ctl1GroundFilter.h>
#include <osg/Math>
#include <algorithm>
#include <cmath>

namespace osgVerse
{
    namespace
    {
        struct CutPolygon
        {
            std::vector<osg::Vec2> p;      // CCW
            float x0, y0, x1, y1;
        };

        struct LevelBox
        {
            float x0, y0, x1, y1, delta, feather;
        };

        struct LevelPolygon
        {
            CutPolygon poly;
            float delta;
        };

        struct GroundData
        {
            std::vector<CutPolygon> cuts;
            std::vector<LevelBox> levels;
            std::vector<LevelPolygon> polyLevels;
            std::vector<std::string> sections;   // empty: all
        };

        GroundData& groundData()
        {
            static GroundData s_data;
            return s_data;
        }

        static float cross2(const osg::Vec2& u, const osg::Vec2& v)
        { return u.x() * v.y() - u.y() * v.x(); }

        static float levelAt(float x, float y)
        {
            const std::vector<LevelBox>& boxes = groundData().levels;
            float total = 0.0f;
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                const LevelBox& b = boxes[i];
                if (x < b.x0 || x > b.x1 || y < b.y0 || y > b.y1) continue;
                float k = 1.0f;
                if (b.feather > 0.0f)
                {
                    float depth = osg::minimum(osg::minimum(x - b.x0, b.x1 - x),
                                               osg::minimum(y - b.y0, b.y1 - y));
                    k = osg::clampBetween(depth / b.feather, 0.0f, 1.0f);
                }
                total += b.delta * k;
            }
            const std::vector<LevelPolygon>& polys = groundData().polyLevels;
            for (size_t i = 0; i < polys.size(); ++i)
            {
                const CutPolygon& c = polys[i].poly;
                if (x < c.x0 || x > c.x1 || y < c.y0 || y > c.y1) continue;
                bool inside = true;
                for (size_t k = 0; k < c.p.size() && inside; ++k)
                {
                    const osg::Vec2& a = c.p[k];
                    const osg::Vec2& b = c.p[(k + 1) % c.p.size()];
                    if (cross2(b - a, osg::Vec2(x, y) - a) < 0.0f) inside = false;
                }
                if (inside) total += polys[i].delta;
            }
            return total;
        }

        // Keeps the part of `poly` inside (or outside) the half-plane left of a->b,
        // for a CCW polygon whose interior is on the left of every edge.
        static void clipHalfPlane(const std::vector<osg::Vec2>& poly, const osg::Vec2& a,
                                  const osg::Vec2& b, bool keepInside,
                                  std::vector<osg::Vec2>& out)
        {
            out.clear();
            if (poly.size() < 3) return;
            osg::Vec2 e = b - a;
            float sign = keepInside ? 1.0f : -1.0f;
            float fp = sign * cross2(e, poly.back() - a);
            for (size_t i = 0; i < poly.size(); ++i)
            {
                float fq = sign * cross2(e, poly[i] - a);
                if ((fp >= 0.0f) != (fq >= 0.0f))
                {
                    float t = fp / (fp - fq);
                    out.push_back(poly.back() + (poly[i] - poly.back()) * t);
                }
                if (fq >= 0.0f) out.push_back(poly[i]);
                fp = fq;
            }
        }

        static void fanTriangles(const std::vector<osg::Vec2>& poly, std::vector<osg::Vec2>& out)
        {
            for (size_t i = 1; i + 1 < poly.size(); ++i)
            {
                out.push_back(poly[0]); out.push_back(poly[i]); out.push_back(poly[i + 1]);
            }
        }

        // Splits `poly` by a convex cut polygon: `inside` receives the part to
        // drop, `outside` the rest (fanned into triangles).
        static void splitByPolygon(const std::vector<osg::Vec2>& poly, const CutPolygon& cut,
                                   std::vector<osg::Vec2>& outside, bool& removed)
        {
            outside.clear(); removed = false;
            std::vector<osg::Vec2> rest = poly, piece;
            for (size_t k = 0; k < cut.p.size() && !rest.empty(); ++k)
            {
                const osg::Vec2& a = cut.p[k];
                const osg::Vec2& b = cut.p[(k + 1) % cut.p.size()];
                clipHalfPlane(rest, a, b, false, piece);
                if (piece.size() >= 3) fanTriangles(piece, outside);
                clipHalfPlane(rest, a, b, true, piece);
                rest.swap(piece);
            }
            // `rest` is the piece inside the cut: dropped
            if (rest.size() >= 3)
            {
                float area2 = 0.0f;
                for (size_t i = 0; i < rest.size(); ++i)
                    area2 += cross2(rest[i], rest[(i + 1) % rest.size()]);
                if (fabsf(area2) > 1e-3f) removed = true;
            }
        }
    }

    void Ctl1GroundFilter::setSections(const std::vector<std::string>& names)
    {
        groundData().sections = names;
    }

    void Ctl1GroundFilter::addCut(const std::vector<osg::Vec2>& polygon)
    {
        if (polygon.size() < 3) return;
        CutPolygon c;
        c.p = polygon;
        c.x0 = c.y0 = 1e30f; c.x1 = c.y1 = -1e30f;
        float area2 = 0.0f;
        for (size_t i = 0; i < c.p.size(); ++i)
        {
            c.x0 = osg::minimum(c.x0, c.p[i].x()); c.x1 = osg::maximum(c.x1, c.p[i].x());
            c.y0 = osg::minimum(c.y0, c.p[i].y()); c.y1 = osg::maximum(c.y1, c.p[i].y());
            area2 += cross2(c.p[i], c.p[(i + 1) % c.p.size()]);
        }
        if (area2 < 0.0f) std::reverse(c.p.begin(), c.p.end());   // CCW
        groundData().cuts.push_back(c);
    }

    void Ctl1GroundFilter::addLevel(float x0, float y0, float x1, float y1, float delta, float feather)
    {
        LevelBox b; b.x0 = x0; b.y0 = y0; b.x1 = x1; b.y1 = y1;
        b.delta = delta; b.feather = osg::maximum(feather, 0.0f);
        groundData().levels.push_back(b);
    }

    void Ctl1GroundFilter::addLevelPolygon(const std::vector<osg::Vec2>& polygon, float delta)
    {
        if (polygon.size() < 3) return;
        CutPolygon c;
        c.p = polygon;
        c.x0 = c.y0 = 1e30f; c.x1 = c.y1 = -1e30f;
        float area2 = 0.0f;
        for (size_t i = 0; i < c.p.size(); ++i)
        {
            c.x0 = osg::minimum(c.x0, c.p[i].x()); c.x1 = osg::maximum(c.x1, c.p[i].x());
            c.y0 = osg::minimum(c.y0, c.p[i].y()); c.y1 = osg::maximum(c.y1, c.p[i].y());
            area2 += cross2(c.p[i], c.p[(i + 1) % c.p.size()]);
        }
        if (area2 < 0.0f) std::reverse(c.p.begin(), c.p.end());
        LevelPolygon lp; lp.poly = c; lp.delta = delta;
        groundData().polyLevels.push_back(lp);
    }

    void Ctl1GroundFilter::clear()
    {
        GroundData& d = groundData();
        d.cuts.clear(); d.levels.clear(); d.polyLevels.clear(); d.sections.clear();
    }

    bool Ctl1GroundFilter::isEmpty()
    {
        const GroundData& d = groundData();
        return d.cuts.empty() && d.levels.empty() && d.polyLevels.empty();
    }

    bool Ctl1GroundFilter::applySection(const char* name, const float* in, size_t count,
                                        double ox, double oz, std::vector<float>& out)
    {
        if (!in || count < 9 || isEmpty()) return false;
        const GroundData& d = groundData();
        if (!d.sections.empty())
        {
            bool listed = false;
            for (size_t i = 0; i < d.sections.size() && !listed; ++i)
                listed = (d.sections[i] == name);
            if (!listed) return false;
        }
        const bool hasCut = !d.cuts.empty();
        const bool hasLevel = !d.levels.empty();
        if (!hasCut && !hasLevel) return false;

        out.clear();
        out.reserve(count + count / 4);
        bool changed = false;

        for (size_t i = 0; i + 8 < count; i += 9)
        {
            // world y of the three corners
            float wy[3] = { (float)(-(oz + in[i + 2])), (float)(-(oz + in[i + 5])),
                            (float)(-(oz + in[i + 8])) };
            float wx[3] = { (float)(ox + in[i]), (float)(ox + in[i + 3]), (float)(ox + in[i + 6]) };

            std::vector<osg::Vec2> pieces;
            pieces.push_back(osg::Vec2(wx[0], wy[0]));
            pieces.push_back(osg::Vec2(wx[1], wy[1]));
            pieces.push_back(osg::Vec2(wx[2], wy[2]));

            bool cutThis = false;
            for (size_t c = 0; hasCut && c < d.cuts.size() && !pieces.empty(); ++c)
            {
                const CutPolygon& cut = d.cuts[c];
                float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
                for (size_t k = 0; k < pieces.size(); ++k)
                {
                    x0 = osg::minimum(x0, pieces[k].x()); x1 = osg::maximum(x1, pieces[k].x());
                    y0 = osg::minimum(y0, pieces[k].y()); y1 = osg::maximum(y1, pieces[k].y());
                }
                if (x1 < cut.x0 || x0 > cut.x1 || y1 < cut.y0 || y0 > cut.y1) continue;

                std::vector<osg::Vec2> next;
                for (size_t t = 0; t + 2 < pieces.size(); t += 3)
                {
                    std::vector<osg::Vec2> tri(pieces.begin() + t, pieces.begin() + t + 3);
                    std::vector<osg::Vec2> outside; bool removed = false;
                    splitByPolygon(tri, cut, outside, removed);
                    if (removed) cutThis = true;
                    if (!outside.empty()) next.insert(next.end(), outside.begin(), outside.end());
                }
                pieces.swap(next);
            }
            if (cutThis) changed = true;
            if (pieces.empty()) continue;

            // keep the surviving triangles, lifting them if requested
            for (size_t t = 0; t + 2 < pieces.size(); t += 3)
            {
                for (int k = 0; k < 3; ++k)
                {
                    const osg::Vec2& p = pieces[t + k];
                    float dy = hasLevel ? levelAt(p.x(), p.y()) : 0.0f;
                    out.push_back((float)(p.x() - ox));
                    out.push_back(in[i + 1] + dy);      // the soup is flat: one height per triangle
                    out.push_back((float)(-(p.y() + oz)));
                    if (dy != 0.0f) changed = true;
                }
            }
        }
        return changed;
    }

    bool Ctl1GroundFilter::applyTerrain(const float* in, size_t count, int res, double ox, double oz,
                                        std::vector<float>& out)
    {
        if (!in || count == 0 || isEmpty() || res < 1) return false;
        const int n = res + 1;
        if ((int)count != n * n) return false;
        if (groundData().levels.empty() && groundData().polyLevels.empty()) return false;
        const double cell = 512.0 / (double)res;
        out.assign(in, in + count);
        bool changed = false;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
            {
                float wx = (float)(ox + i * cell), wy = (float)(-(oz + j * cell));
                float dy = levelAt(wx, wy);
                if (dy != 0.0f) { out[j * n + i] += dy; changed = true; }
            }
        return changed;
    }
}
