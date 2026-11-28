#include "VectorTileCreator.h"
#include "Utilities.h"
#include <osg/PagedLOD>
#include <osg/ValueObject>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <algorithm>
#include <cmath>
#include <memory>

namespace osgVerse
{
    namespace VectorTileUtils
    {
        static const float CLIP_EPS = 1e-6f;

        /* Clip a polygon ring against an axis-aligned rect in XY (Sutherland-Hodgman, keeps Z). */
        static std::vector<osg::Vec3> clipPolygonRing(const std::vector<osg::Vec3>& poly,
                                                      const osg::BoundingBox& r)
        {
            if (poly.size() < 3) return std::vector<osg::Vec3>();
            std::vector<osg::Vec3> in = poly, out;
            const float xmin = r.xMin() - CLIP_EPS, xmax = r.xMax() + CLIP_EPS;
            const float ymin = r.yMin() - CLIP_EPS, ymax = r.yMax() + CLIP_EPS;
            for (int plane = 0; plane < 4; ++plane)
            {
                if (in.empty()) break;
                out.clear();
                for (size_t i = 0; i < in.size(); ++i)
                {
                    const osg::Vec3& cur = in[i];
                    const osg::Vec3& nxt = in[(i + 1) % in.size()];
                    float cC = (plane == 0) ? cur.x() : (plane == 1) ? cur.y()
                             : (plane == 2) ? cur.x() : cur.y();
                    float cN = (plane == 0) ? nxt.x() : (plane == 1) ? nxt.y()
                             : (plane == 2) ? nxt.x() : nxt.y();
                    float lo = (plane == 0) ? xmin : (plane == 1) ? ymin : 0.f;
                    float hi = (plane == 2) ? xmax : (plane == 3) ? ymax : 0.f;
                    float distC = (plane < 2) ? (cC - lo) : (hi - cC);
                    float distN = (plane < 2) ? (cN - lo) : (hi - cN);
                    bool inC = distC >= 0.f, inN = distN >= 0.f;
                    if (inC) out.push_back(cur);
                    if (inC != inN)
                    {
                        float t = distC / (distC - distN);
                        out.push_back(cur + (nxt - cur) * t);
                    }
                }
                in.swap(out);
            }
            return in;
        }

        /* Clip a polyline chain against the rect; returns resulting chains. */
        static std::vector<std::vector<osg::Vec3>> clipLineChain(const std::vector<osg::Vec3>& pts,
                                                                 const osg::BoundingBox& r)
        {
            std::vector<std::vector<osg::Vec3>> chains;
            if (pts.size() < 2) return chains;
            auto inside = [&](const osg::Vec3& p)
            { return p.x() >= r.xMin() - CLIP_EPS && p.x() <= r.xMax() + CLIP_EPS &&
                     p.y() >= r.yMin() - CLIP_EPS && p.y() <= r.yMax() + CLIP_EPS; };
            auto intersect = [&](const osg::Vec3& a, const osg::Vec3& b) -> osg::Vec3
            {   // Liang-Barsky clip of segment a->b onto the rect
                float dx = b.x() - a.x(), dy = b.y() - a.y();
                float t0 = 0.f, t1 = 1.f;
                auto clipAxis = [&t0, &t1](float p, float q) -> bool
                {
                    if (p == 0.f) return q >= 0.f;
                    float t = q / p;
                    if (p < 0.f) { if (t > t1) return false; if (t > t0) t0 = t; }
                    else { if (t < t0) return false; if (t < t1) t1 = t; }
                    return true;
                };
                if (!clipAxis(-dx, a.x() - r.xMin())) return a;
                if (!clipAxis(dx, r.xMax() - a.x())) return a;
                if (!clipAxis(-dy, a.y() - r.yMin())) return a;
                if (!clipAxis(dy, r.yMax() - a.y())) return a;
                return a + (b - a) * t0;
            };

            std::vector<osg::Vec3> cur;
            for (size_t i = 0; i < pts.size(); ++i)
            {
                bool pIn = inside(pts[i]);
                if (pIn)
                {
                    if (cur.empty() && i > 0 && !inside(pts[i - 1]))
                        cur.push_back(intersect(pts[i - 1], pts[i]));
                    cur.push_back(pts[i]);
                }
                else if (!cur.empty())
                {
                    cur.push_back(intersect(pts[i - 1], pts[i]));
                    chains.push_back(cur);
                    cur.clear();
                }
            }
            if (cur.size() >= 2) chains.push_back(cur);
            return chains;
        }

        /* Clip individual segments (GL_LINES pairs). */
        static std::vector<std::vector<osg::Vec3>> clipSegments(const std::vector<osg::Vec3>& pts,
                                                                const osg::BoundingBox& r)
        {
            std::vector<std::vector<osg::Vec3>> chains;
            for (size_t i = 0; i + 1 < pts.size(); i += 2)
            {
                std::vector<std::vector<osg::Vec3>> segs =
                    clipLineChain(std::vector<osg::Vec3>(pts.begin() + i, pts.begin() + i + 2), r);
                chains.insert(chains.end(), segs.begin(), segs.end());
            }
            return chains;
        }

        /* Materialize a clipped feature (deep-copied attribute carrier). */
        struct ClippedFeature
        {
            osg::ref_ptr<Feature> feature;
            osg::BoundingBox bound;
        };

        static ClippedFeature clipFeature(const Feature* src, const osg::BoundingBox& r)
        {
            ClippedFeature cf;
            if (!src) return cf;
            osg::ref_ptr<Feature> nf = new Feature;
            nf->setType(src->getType()); nf->setName(src->getName());

            const osg::UserDataContainer* udc = src->getUserDataContainer();
            if (udc)
            {
                osg::UserDataContainer* tdc = nf->getOrCreateUserDataContainer();
                for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
                {
                    osg::ref_ptr<osg::Object> obj =
                        osg::clone(udc->getUserObject(i), osg::CopyOp::SHALLOW_COPY);
                    if (obj.valid()) tdc->addUserObject(obj.get());
                }
            }

            for (size_t i = 0; i < src->getPointList().size(); ++i)
            {
                const osg::Vec3Array* arr = src->getPointList()[i].get();
                if (!arr) continue;
                std::vector<osg::Vec3> pts(arr->begin(), arr->end());
                GLenum t = src->getType();
                std::vector<std::vector<osg::Vec3>> results;
                if (t == GL_POINTS)
                {
                    std::vector<osg::Vec3> clipped;
                    for (size_t k = 0; k < pts.size(); ++k)
                        if (pts[k].x() >= r.xMin() && pts[k].x() <= r.xMax() &&
                            pts[k].y() >= r.yMin() && pts[k].y() <= r.yMax())
                            clipped.push_back(pts[k]);
                    if (!clipped.empty()) results.push_back(clipped);
                }
                else if (t == GL_POLYGON || t == GL_LINE_LOOP)
                {
                    std::vector<osg::Vec3> clipped = clipPolygonRing(pts, r);
                    if (clipped.size() >= 3) results.push_back(clipped);
                }
                else if (t == GL_LINES) { results = clipSegments(pts, r); }
                else { results = clipLineChain(pts, r); }

                for (size_t j = 0; j < results.size(); ++j)
                {
                    osg::ref_ptr<osg::Vec3Array> va =
                        new osg::Vec3Array(results[j].begin(), results[j].end());
                    nf->addPoints(va.get());
                }
            }
            if (nf->getPointList().empty()) return cf;
            cf.feature = nf; cf.bound = nf->getBound();
            return cf;
        }

        /* Copy all user objects (attributes) from one object onto another. */
        static void copyAttributes(const osg::Object* src, osg::Object* dst)
        {
            if (!src || !dst) return;
            const osg::UserDataContainer* fUdc = src->getUserDataContainer();
            if (!fUdc) return;
            osg::UserDataContainer* gUdc = dst->getOrCreateUserDataContainer();
            for (unsigned int k = 0; k < fUdc->getNumUserObjects(); ++k)
            {
                osg::ref_ptr<osg::Object> obj =
                    osg::clone(fUdc->getUserObject(k), osg::CopyOp::SHALLOW_COPY);
                if (obj.valid()) gUdc->addUserObject(obj.get());
            }
        }

        static osg::ref_ptr<osg::Geode> buildGeode(
            const std::vector<osg::ref_ptr<Feature>>& features, const osg::BoundingBox& clipRect)
        {
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            for (size_t i = 0; i < features.size(); ++i)
            {
                ClippedFeature cf = clipFeature(features[i].get(), clipRect);
                if (!cf.feature.valid()) continue;
                osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
                geom->setName(cf.feature->getName());
                osgVerse::addFeatureToGeometry(*cf.feature, geom.get(), true);
                if (geom->getNumPrimitiveSets() == 0) continue;
                copyAttributes(cf.feature.get(), geom.get());
                geode->addDrawable(geom.get());
            }
            if (geode->getNumDrawables() == 0) return NULL;
            return geode;
        }
    }
}

namespace osgVerse
{
    struct VTileNode
    {
        osg::BoundingBox rect;
        std::vector<osg::ref_ptr<Feature>> features;  // features intersecting this rect
        std::vector<VTileNode*> children;
        int depth;
        std::string tilePath;
        osg::ref_ptr<osg::Geode> content;
        VTileNode() : depth(0) {}
        ~VTileNode() { for (size_t i = 0; i < children.size(); ++i) delete children[i]; }
    };

    VectorTileCreator::VectorTileCreator() : _numTiles(0), _geographic(false) {}
    VectorTileCreator::~VectorTileCreator() {}

    static VTileNode* buildTree(FeatureCollection* fc, const osg::BoundingBox& rect,
                                int depth, const VectorTileCreator::Parameters& p)
    {
        VTileNode* node = new VTileNode;
        node->rect = rect; node->depth = depth;
        for (size_t i = 0; i < fc->features.size(); ++i)
        {
            Feature* f = fc->features[i].get();
            if (!f) continue;
            const osg::BoundingBox& fb = f->getBound();
            if (fb.valid() && fb.intersects(rect)) node->features.push_back(f);
        }

        bool canSplit = depth < p.maxSplitLevels &&
            (int)node->features.size() > p.maxFeaturesPerTile;
        if (!canSplit) return node;

        int axis = depth % 2;
        std::vector<float> cvals;
        for (size_t i = 0; i < node->features.size(); ++i)
        {
            const osg::Vec3& c = node->features[i]->getBound().center();
            cvals.push_back(axis == 0 ? c.x() : c.y());
        }
        std::sort(cvals.begin(), cvals.end());
        float q = cvals[cvals.size() / 2];
        float lo = (axis == 0) ? rect.xMin() : rect.yMin();
        float hi = (axis == 0) ? rect.xMax() : rect.yMax();
        if (q <= lo + 1e-4f || q >= hi - 1e-4f) return node;  // degenerate, keep as leaf

        osg::BoundingBox left = rect, right = rect;
        if (axis == 0) { left.xMax() = q; right.xMin() = q; }
        else { left.yMax() = q; right.yMin() = q; }

        VTileNode* l = buildTree(fc, left, depth + 1, p);
        VTileNode* r = buildTree(fc, right, depth + 1, p);
        if (r->features.empty() || l->features.empty())
        { delete l; delete r; return node; }  // split ineffective, keep as leaf
        node->children.push_back(l);
        node->children.push_back(r);
        return node;
    }

    static void assignPaths(VTileNode* node, const std::string& parentPath)
    {
        // Root keeps the exact top-grid name (Tile_+001_+000); only its LOD children
        // receive the "_L<depth>_<x>_<y>" suffix, like the other tile creators.
        if (node->depth == 0) node->tilePath = parentPath;
        else
        {
            std::ostringstream nameBuf;
            nameBuf << "_L" << node->depth << "_" << (int)(node->rect.xMin() * 10)
                    << "_" << (int)(node->rect.yMin() * 10);
            node->tilePath = parentPath + nameBuf.str();
        }
        for (size_t i = 0; i < node->children.size(); ++i)
            assignPaths(node->children[i], node->tilePath);
    }

    static void buildContent(VTileNode* node, const VectorTileCreator::Parameters& p)
    {
        if (!node->children.empty())
        {   // Internal node: coarse content clipped to the exact rect (children REPLACE it)
            node->content = VectorTileUtils::buildGeode(node->features, node->rect);
            for (size_t i = 0; i < node->children.size(); ++i) buildContent(node->children[i], p);
        }
        else
        {
            float w = node->rect.xMax() - node->rect.xMin();
            float h = node->rect.yMax() - node->rect.yMin();
            float buffer = std::max(w, h) * p.bufferRatio;
            osg::BoundingBox buffered = node->rect;
            buffered.xMin() -= buffer; buffered.xMax() += buffer;
            buffered.yMin() -= buffer; buffered.yMax() += buffer;
            node->content = VectorTileUtils::buildGeode(node->features, buffered);
        }
    }

    static osg::Node* wrapTile(VTileNode* node, const std::string& tileName,
                               const std::vector<std::string>& childFiles,
                               const VectorTileCreator::Parameters& p)
    {
        if (childFiles.empty())
        {
            if (!node->content.valid()) return NULL;
            node->content->setName(tileName);
            return node->content.get();
        }

        osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
        plod->setName(tileName);
        plod->setDatabasePath("");
        plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
        plod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
        float w = node->rect.xMax() - node->rect.xMin();
        float h = node->rect.yMax() - node->rect.yMin();
        osg::Vec3 c = node->rect.center();
        float radius = 0.5f * sqrtf(w * w + h * h) + 1.0f;
        plod->setCenter(c); plod->setRadius(radius);
        if (node->content.valid())
        {
            plod->addChild(node->content.get());
            plod->setRange(0, 0.f, p.pixelSizeThreshold);
        }
        for (size_t i = 0; i < childFiles.size(); ++i)
        {
            plod->setFileName(1 + (int)i, childFiles[i]);
            plod->setRange(1 + (int)i, p.pixelSizeThreshold, FLT_MAX);
        }
        return plod.release();
    }

    static bool writeTileRecursive(int* numTiles, VTileNode* node, const std::string& outputDir,
                                   const VectorTileCreator::Parameters& p, const osg::Vec3d& originLLA)
    {
        if (!node) return true;
        std::vector<std::string> childFiles;
        for (size_t i = 0; i < node->children.size(); ++i)
        {
            if (!writeTileRecursive(numTiles, node->children[i], outputDir, p, originLLA)) return false;
            childFiles.push_back(node->children[i]->tilePath + ".osgb");
        }
        osg::ref_ptr<osg::Node> content = wrapTile(node, node->tilePath, childFiles, p);
        if (!content.valid()) return true;
        content->setUserValue("OriginLLA", originLLA);
        content->setUserValue("TileRect",
            osg::Vec4(node->rect.xMin(), node->rect.yMin(), node->rect.xMax(), node->rect.yMax()));

        osg::ref_ptr<osgDB::Options> options = new osgDB::Options("WriteImageHint=IncludeFile");
        std::string mainFile = outputDir + "/" + node->tilePath + ".osgb";
        if (!osgVerse::writeNodeFileUtf8(*content, mainFile, options.get()))
        { OSG_WARN << "[VectorTileCreator] Failed writing " << mainFile << std::endl; return false; }
        (*numTiles)++;

        if (p.writeFeatureObjects)
        {
            osg::ref_ptr<FeatureCollection> leafFc = new FeatureCollection;
            for (size_t i = 0; i < node->features.size(); ++i)
                leafFc->features.push_back(node->features[i]);
            std::string fcFile = outputDir + "/" + node->tilePath + "_features.osgt";
            osgDB::writeObjectFile(*leafFc, fcFile);
        }
        return true;
    }

    bool VectorTileCreator::run(osgVerse::FeatureCollection* features, const std::string& outputDir)
    {
        if (!features || features->features.empty())
        { OSG_WARN << "[VectorTileCreator] Empty feature collection" << std::endl; return false; }
        if (!outputDir.empty()) osgVerse::makeDirectoryUtf8(outputDir);

        // Detect geographic degrees and convert to local ENU meters if needed
        _geographic = false;
        _originLLA.set(0.0, 0.0, 0.0);
        osg::BoundingBox bound = features->bound;
        TileTopGrid grid;
        bool degGrid = false;
        double mx = 0.0, my = 0.0;
        if (TileTopGrid::looksGeographic(bound))
        {
            _geographic = true;
            _originLLA.set(bound.center().x(), bound.center().y(), bound.center().z());
            const double deg2rad = 3.14159265358979323846 / 180.0;
            double lon0 = _originLLA.x(), lat0 = _originLLA.y();
            mx = 6378137.0 * cos(lat0 * deg2rad) * deg2rad;
            my = 6378137.0 * deg2rad;

            if (_params.topGrid.mode == TileTopGridOptions::GEOGRAPHIC)
            {   // A lon/lat top grid must be computed in degree space, before conversion
                if (!grid.compute(bound, features->features.size(), _params.topGrid, true))
                {
                    OSG_WARN << "[VectorTileCreator] Invalid GEOGRAPHIC top-grid options, "
                             << "falling back to a single root tile" << std::endl;
                }
                else degGrid = true;
            }

            for (size_t i = 0; i < features->features.size(); ++i)
            {
                Feature* f = features->features[i].get();
                if (!f) continue;
                std::vector<osg::ref_ptr<osg::Vec3Array>> arrays;
                for (size_t j = 0; j < f->getPointList().size(); ++j)
                {
                    osg::ref_ptr<osg::Vec3Array> arr = f->getPointList()[j];
                    if (!arr.valid()) continue;
                    for (size_t k = 0; k < arr->size(); ++k)
                    {
                        osg::Vec3& pt = (*arr)[k];
                        pt.set((float)((pt.x() - lon0) * mx), (float)((pt.y() - lat0) * my), pt.z());
                    }
                    arrays.push_back(arr);
                }
                f->clearAllPoints();
                for (size_t j = 0; j < arrays.size(); ++j) f->addPoints(arrays[j].get());
            }
            // The collection bound is stale (degrees); rebuild from converted features
            features->bound = osg::BoundingBox();
            for (size_t i = 0; i < features->features.size(); ++i)
            {
                Feature* f = features->features[i].get();
                if (f && f->getBound().valid()) features->bound.expandBy(f->getBound());
            }
            bound = features->bound;
        }

        if (!degGrid)
        {
            if (!grid.compute(bound, features->features.size(), _params.topGrid, false))
            {
                if (_params.topGrid.mode != TileTopGridOptions::SINGLE)
                {
                    OSG_WARN << "[VectorTileCreator] Invalid top-grid options, falling back "
                             << "to a single root tile" << std::endl;
                    TileTopGridOptions fallback;
                    fallback.mode = TileTopGridOptions::SINGLE;
                    grid.compute(bound, features->features.size(), fallback, false);
                }
            }
        }

        // Build + write one pyramid per top cell (oblique-photography style: the osgb
        // side keeps independent pyramids; 3D Tiles references them all in tileset.json)
        _numTiles = 0;
        _rootTileFileNames.clear();
        for (size_t c = 0; c < grid.cells.size(); ++c)
        {
            const TileTopGrid::Cell& cell = grid.cells[c];
            osg::BoundingBox cellRect = cell.rect;
            if (degGrid)
            {   // Transform the degree-space cell rect into the local ENU meter frame
                cellRect.set(
                    osg::Vec3((float)((cell.rect.xMin() - _originLLA.x()) * mx),
                              (float)((cell.rect.yMin() - _originLLA.y()) * my), cell.rect.zMin()),
                    osg::Vec3((float)((cell.rect.xMax() - _originLLA.x()) * mx),
                              (float)((cell.rect.yMax() - _originLLA.y()) * my), cell.rect.zMax()));
            }

            float pad = std::max(cellRect.xMax() - cellRect.xMin(),
                                 cellRect.yMax() - cellRect.yMin()) * 0.01f;
            osg::BoundingBox padded = cellRect;
            padded.xMin() -= pad; padded.xMax() += pad;
            padded.yMin() -= pad; padded.yMax() += pad;
            std::unique_ptr<VTileNode> root(buildTree(features, padded, 0, _params));
            if (root->features.empty()) continue;  // empty cell, nothing to write
            assignPaths(root.get(), TileTopGrid::tileNameFor(
                _params.rootTileName, cell.ix, cell.iy));
            buildContent(root.get(), _params);

            if (!writeTileRecursive(&_numTiles, root.get(), outputDir, _params, _originLLA))
                return false;
            std::string rootFile = outputDir + "/" + root->tilePath + ".osgb";
            if (osgDB::fileExists(rootFile))  // wrapTile may skip a root with no renderable geometry
                _rootTileFileNames.push_back(rootFile);
        }
        _rootTileFileName = _rootTileFileNames.empty() ? std::string() : _rootTileFileNames.front();
        return !_rootTileFileNames.empty();
    }
}
