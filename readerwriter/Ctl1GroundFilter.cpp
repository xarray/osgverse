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

        // Emits a triangle whose vertices take different level deltas: it is
        // bisected on the edge with the largest difference until the two sides
        // meet within `STEP`, so a coarse lawn triangle follows the pit's edge
        // instead of tilting across it.
        static const float STEP = 0.06f;

        // Does an edit polygon reach into this triangle's box? A lawn face can be
        // large enough to swallow the whole pit with all three corners outside,
        // and then every vertex reads "unmoved" and the face stays at park level.
        static bool editNear(const osg::Vec2 p[3])
        {
            float x0 = osg::minimum(p[0].x(), osg::minimum(p[1].x(), p[2].x()));
            float x1 = osg::maximum(p[0].x(), osg::maximum(p[1].x(), p[2].x()));
            float y0 = osg::minimum(p[0].y(), osg::minimum(p[1].y(), p[2].y()));
            float y1 = osg::maximum(p[0].y(), osg::maximum(p[1].y(), p[2].y()));
            const GroundData& d = groundData();
            for (size_t i = 0; i < d.polyLevels.size(); ++i)
            {
                const CutPolygon& c = d.polyLevels[i].poly;
                if (x1 >= c.x0 && x0 <= c.x1 && y1 >= c.y0 && y0 <= c.y1) return true;
            }
            for (size_t i = 0; i < d.levels.size(); ++i)
            {
                const LevelBox& b = d.levels[i];
                if (x1 >= b.x0 && x0 <= b.x1 && y1 >= b.y0 && y0 <= b.y1) return true;
            }
            return false;
        }

        // True when no edit polygon reaches into the face's box (a cheap "leave it
        // alone" test, so the whole city is not subdivided).
        static bool inOneLevel(const osg::Vec2 p[3], const float dy[3])
        {
            (void)dy;
            return !editNear(p);
        }

        static void emitSplit(std::vector<float>& out, const osg::Vec2 p[3], const float dy[3],
                              float baseY, double ox, double oz, int depth)
        {
            float dmin = osg::minimum(dy[0], osg::minimum(dy[1], dy[2]));
            float dmax = osg::maximum(dy[0], osg::maximum(dy[1], dy[2]));
            float e01 = (p[1] - p[0]).length(), e12 = (p[2] - p[1]).length();
            float e20 = (p[0] - p[2]).length();
            float emax = osg::maximum(e01, osg::maximum(e12, e20));
            bool differs = (dmax - dmin) >= STEP;
            bool straddles = !differs && emax > 1.5f && editNear(p);
            if ((!differs && !straddles) || depth > 14 || emax < 1.0f)
            {
                for (int k = 0; k < 3; ++k)
                {
                    out.push_back((float)(p[k].x() - ox));
                    out.push_back(baseY + dy[k]);
                    out.push_back((float)(-(p[k].y() + oz)));
                }
                return;
            }
            // a face that spans an edit without touching it is split at its
            // centroid: bisecting edges alone may never land a vertex inside the
            // polygon, so the face would keep lid-ing the pit
            if (!differs && straddles && depth < 6)
            {
                osg::Vec2 mid((p[0].x() + p[1].x() + p[2].x()) / 3.0f,
                              (p[0].y() + p[1].y() + p[2].y()) / 3.0f);
                float dm = levelAt(mid.x(), mid.y());
                for (int k = 0; k < 3; ++k)
                {
                    int j = (k + 1) % 3;
                    osg::Vec2 t[3] = { p[k], p[j], mid };
                    float e[3] = { dy[k], dy[j], dm };
                    emitSplit(out, t, e, baseY, ox, oz, depth + 1);
                }
                return;
            }

            // the edge with the largest level difference, or the longest edge when
            // the face spans an edit without touching it
            int i = 0;
            float d01 = fabsf(dy[0] - dy[1]), d12 = fabsf(dy[1] - dy[2]), d20 = fabsf(dy[2] - dy[0]);
            if (!differs)
            {
                if (e12 >= e01 && e12 >= e20) i = 1;
                else if (e20 >= e01 && e20 >= e12) i = 2;
            }
            else if (d12 >= d01 && d12 >= d20) i = 1;
            else if (d20 >= d01 && d20 >= d12) i = 2;
            int j = (i + 1) % 3, k = (i + 2) % 3;
            osg::Vec2 mid = (p[i] + p[j]) * 0.5f;
            // sample the edit at the midpoint: the delta is a step (in or out), so
            // averaging the two ends would converge to a ramp instead of a step
            float dmid = levelAt(mid.x(), mid.y());

            osg::Vec2 t0[3] = { p[i], mid, p[k] };  float e0[3] = { dy[i], dmid, dy[k] };
            osg::Vec2 t1[3] = { mid, p[j], p[k] };  float e1[3] = { dmid, dy[j], dy[k] };
            emitSplit(out, t0, e0, baseY, ox, oz, depth + 1);
            emitSplit(out, t1, e1, baseY, ox, oz, depth + 1);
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

    bool Ctl1GroundFilter::insideEdit(float x, float y)
    {
        const GroundData& d = groundData();
        for (size_t i = 0; i < d.cuts.size(); ++i)
        {
            const CutPolygon& c = d.cuts[i];
            if (x < c.x0 || x > c.x1 || y < c.y0 || y > c.y1) continue;
            bool inside = true;
            for (size_t k = 0; k < c.p.size() && inside; ++k)
            {
                const osg::Vec2& a = c.p[k];
                const osg::Vec2& b = c.p[(k + 1) % c.p.size()];
                if (cross2(b - a, osg::Vec2(x, y) - a) < 0.0f) inside = false;
            }
            if (inside) return true;
        }
        for (size_t i = 0; i < d.polyLevels.size(); ++i)
        {
            const CutPolygon& c = d.polyLevels[i].poly;
            if (x < c.x0 || x > c.x1 || y < c.y0 || y > c.y1) continue;
            bool inside = true;
            for (size_t k = 0; k < c.p.size() && inside; ++k)
            {
                const osg::Vec2& a = c.p[k];
                const osg::Vec2& b = c.p[(k + 1) % c.p.size()];
                if (cross2(b - a, osg::Vec2(x, y) - a) < 0.0f) inside = false;
            }
            if (inside) return true;
        }
        return false;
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
        const bool hasLevel = !d.levels.empty() || !d.polyLevels.empty();
        if (!hasCut && !hasLevel) return false;

        out.clear();
        out.reserve(count + count / 4);
        bool changed = false;

        size_t moved = 0;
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

            // keep the surviving triangles, lifting or sinking them if asked
            for (size_t t = 0; t + 2 < pieces.size(); t += 3)
            {
                float dy[3] = { 0.0f, 0.0f, 0.0f };
                if (hasLevel)
                    for (int k = 0; k < 3; ++k)
                        dy[k] = levelAt(pieces[t + k].x(), pieces[t + k].y());
                osg::Vec2 tp[3] = { pieces[t], pieces[t + 1], pieces[t + 2] };
                // An equal-delta face still has to be split when an edit reaches
                // into it: a lawn face can be big enough to lid the whole pit with
                // all three corners outside, and then a vertex-level test sees
                // nothing to do.
                float e01 = (tp[1] - tp[0]).length(), e12 = (tp[2] - tp[1]).length();
                float e20 = (tp[0] - tp[2]).length();
                bool spansEdit = hasLevel && !inOneLevel(tp, dy) &&
                                 osg::maximum(e01, osg::maximum(e12, e20)) > 1.5f;
                bool equal = (dy[0] == dy[1] && dy[1] == dy[2]);
                if (equal && !spansEdit)
                {
                    for (int k = 0; k < 3; ++k)
                    {
                        out.push_back((float)(tp[k].x() - ox));
                        out.push_back(in[i + 1] + dy[k]);
                        out.push_back((float)(-(tp[k].y() + oz)));
                    }
                    if (dy[0] != 0.0f) { changed = true; moved += 3; }
                }
                else
                {
                    emitSplit(out, tp, dy, in[i + 1], ox, oz, 0);
                    changed = true; moved += 3;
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
                // The grid is coarse (16 m at res 32): a vertex just outside the
                // edit keeps the whole cell at park level and lids the pit. Take
                // the edit from a neighbouring sample so the cell follows it.
                if (dy == 0.0f)
                {
                    const float f = (float)cell;
                    float d2 = levelAt(wx + f, wy); if (d2 == 0.0f) d2 = levelAt(wx - f, wy);
                    if (d2 == 0.0f) d2 = levelAt(wx, wy + f);
                    if (d2 == 0.0f) d2 = levelAt(wx, wy - f);
                    dy = d2;
                }
                if (dy != 0.0f) { out[j * n + i] += dy; changed = true; }
            }
        return changed;
    }
}
