#include "SaveScene3dtiles.h"
#include "SaveSceneGLTF.h"
#include <modeling/GaussianGeometry.h>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgUtil/Simplifier>
#include <sstream>
#include <fstream>
#include <functional>
#include <memory>
#include <cstring>
#include <cmath>
#include "3rdparty/picojson.h"

namespace osgVerse
{
    namespace TileUtils
    {
        /* Collect all geometries under a subtree, baking transforms. */
        struct TileGeometryCollector : public osg::NodeVisitor
        {
            TileGeometryCollector() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN) {}

            void apply(osg::MatrixTransform& mt) override
            { _matrixStack.push_back(mt.getMatrix() * getCurrentMatrix()); traverse(mt); _matrixStack.pop_back(); }

            void apply(osg::Geometry& geom) override
            {
                if (dynamic_cast<osgVerse::GaussianGeometry*>(&geom)) return;  // not a glTF mesh
                osg::ref_ptr<osg::Geometry> cloned =
                    osg::clone(&geom, osg::CopyOp::DEEP_COPY_ARRAYS | osg::CopyOp::DEEP_COPY_PRIMITIVES);
                if (_matrixStack.size() > 0)
                {
                    const osg::Matrix& m = _matrixStack.back();
                    osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(cloned->getVertexArray());
                    if (va)
                    {
                        osg::Vec3Array* nv = new osg::Vec3Array(va->size());
                        for (size_t i = 0; i < va->size(); ++i) (*nv)[i] = (*va)[i] * m;
                        cloned->setVertexArray(nv);
                    }
                    osg::Vec3Array* na = dynamic_cast<osg::Vec3Array*>(cloned->getNormalArray());
                    if (na)
                    {
                        osg::Vec3Array* nn = new osg::Vec3Array(na->size());
                        for (size_t i = 0; i < na->size(); ++i)
                            (*nn)[i] = osg::Matrix::transform3x3((*na)[i], m);
                        cloned->setNormalArray(nn, osg::Array::BIND_PER_VERTEX);
                    }
                }
                geometries.push_back(cloned);  // keep ownership (ref_ptr)
            }

            osg::Matrix getCurrentMatrix() const
            { return _matrixStack.empty() ? osg::Matrix::identity() : _matrixStack.back(); }

            std::vector<osg::ref_ptr<osg::Geometry>> geometries;
            std::vector<osg::Matrix> _matrixStack;
        };

        /* Build an ENU -> ECEF 4x4 transform (column-major array as required by 3D Tiles). */
        static std::vector<double> enuToEcefColumnMajor(double lonDeg, double latDeg, double heightM)
        {
            const double deg2rad = 3.14159265358979323846 / 180.0;
            const double a = 6378137.0, e2 = 6.6943799901413165e-3;
            double lon = lonDeg * deg2rad, lat = latDeg * deg2rad;
            double sl = sin(lon), cl = cos(lon), sf = sin(lat), cf = cos(lat);
            double n = a / sqrt(1.0 - e2 * sf * sf);
            std::vector<double> m(16);
            // column 0: east;  column 1: north;  column 2: up;  column 3: translation (ECEF)
            m[0] = -sl;      m[1] = cl;      m[2] = 0.0;    m[3] = 0.0;
            m[4] = -sf * cl; m[5] = -sf * sl; m[6] = cf;    m[7] = 0.0;
            m[8] = cf * cl;  m[9] = cf * sl;  m[10] = sf;   m[11] = 0.0;
            m[12] = (n + heightM) * cf * cl;
            m[13] = (n + heightM) * cf * sl;
            m[14] = (n * (1.0 - e2) + heightM) * sf;
            m[15] = 1.0;
            return m;
        }

        /* Wrap a GLB stream into a b3dm binary with empty feature/batch tables. */
        static void wrapGlbAsB3dm(const std::string& glb, std::string& b3dm)
        {
            std::string featJson = "{\"BATCH_LENGTH\":0}";
            std::string batchJson = "{}";
            while (featJson.size() % 8 != 0) featJson += " ";
            while (batchJson.size() % 8 != 0) batchJson += " ";
            size_t total = 28 + featJson.size() + batchJson.size() + glb.size();

            b3dm.resize(total, 0);
            unsigned char* h = (unsigned char*)&b3dm[0];
            memcpy(h, "b3dm", 4);
            unsigned int version = 1, len = (unsigned int)total;
            unsigned int fJsonLen = (unsigned int)featJson.size(), fBinLen = 0;
            unsigned int bJsonLen = (unsigned int)batchJson.size(), bBinLen = 0;
            memcpy(h + 4, &version, 4); memcpy(h + 8, &len, 4);
            memcpy(h + 12, &fJsonLen, 4); memcpy(h + 16, &fBinLen, 4);
            memcpy(h + 20, &bJsonLen, 4); memcpy(h + 24, &bBinLen, 4);
            memcpy(h + 28, featJson.data(), featJson.size());
            memcpy(h + 28 + featJson.size(), batchJson.data(), batchJson.size());
            memcpy(h + 28 + featJson.size() + batchJson.size(), glb.data(), glb.size());
        }

        static float getExtentOfBox(const osg::BoundingBox& b)
        {
            return std::max(std::max(b.xMax() - b.xMin(), b.yMax() - b.yMin()),
                            b.zMax() - b.zMin());
        }

        /* Compute a URI for fullPath relative to outputDir (forward slashes; "../" when
           the tile file lies outside the tileset dir). Returns fullPath if impossible. */
        static std::string makeRelativeUri(const std::string& fullPath, const std::string& outputDir)
        {
            std::string fp = fullPath, od = outputDir;
            for (size_t i = 0; i < fp.size(); ++i) if (fp[i] == '\\') fp[i] = '/';
            for (size_t i = 0; i < od.size(); ++i) if (od[i] == '\\') od[i] = '/';
            while (od.size() > 1 && od[od.size() - 1] == '/') od.erase(od.size() - 1);
            if (fp.size() > od.size() && fp.compare(0, od.size(), od) == 0 &&
                (od == "/" || fp[od.size()] == '/'))
                return fp.substr(od.size() + 1);

            // Split and drop the common prefix, emitting "../" for remaining output dirs
            std::vector<std::string> pv, dv;
            std::string tok;
            std::istringstream ips(fp), ido(od);
            while (std::getline(ips, tok, '/')) pv.push_back(tok);
            while (std::getline(ido, tok, '/')) dv.push_back(tok);
            if (pv.empty() || dv.empty() || pv[0] != dv[0]) return fp;  // different roots
            size_t common = 0;
            while (common < pv.size() && common < dv.size() && pv[common] == dv[common]) common++;
            std::string result;
            for (size_t i = common; i < dv.size(); ++i) result += "../";
            for (size_t i = common; i < pv.size(); ++i)
            { result += pv[i]; if (i + 1 < pv.size()) result += "/"; }
            return result.empty() ? fullPath : result;
        }

        /* Top-grid root of a tile name: "Tile_+001_+000_L1_0" and
           "Tile_+001_+000_LOD0" both map to "Tile_+001_+000". */
        static std::string topGridRootName(const std::string& tileName)
        {
            for (size_t i = 0; i + 2 < tileName.size(); ++i)
            {
                if (tileName[i] != '_' || tileName[i + 1] != 'L') continue;
                if (isdigit((unsigned char)tileName[i + 2])) return tileName.substr(0, i);
                if (i + 4 < tileName.size() && tileName[i + 2] == 'O' &&
                    tileName[i + 3] == 'D' && isdigit((unsigned char)tileName[i + 4]))
                    return tileName.substr(0, i);
            }
            return tileName;
        }

        /* Write one tile's inline content as a b3dm file; returns the content URI or "". */
        static std::string writeB3dmContent(osg::Node* content, const std::string& tilePath,
                                            const std::string& outputDir,
                                            const SaveScene3dtiles::Parameters& params)
        {
            std::string tileName = osgDB::getNameLessExtension(osgDB::getSimpleFileName(tilePath));
            std::string uriName = tileName + ".b3dm";
            std::string b3dmDir = outputDir;
            if (params.tileSubdirectories)
            {
                // Top grid cell is the only directory level: every LOD tile of that
                // cell is written directly inside it.
                std::string rootName = topGridRootName(tileName);
                b3dmDir = osgDB::concatPaths(outputDir, rootName);
                if (!osgDB::fileExists(b3dmDir)) osgDB::makeDirectory(b3dmDir);
                uriName = rootName + "/" + uriName;
            }
            std::string b3dmPath = osgDB::concatPaths(b3dmDir, tileName + ".b3dm");

            if (params.maxTrianglesPerContent > 0 && params.simplifyContentRatio > 0.f &&
                params.simplifyContentRatio < 1.f)
            {
                osgUtil::Simplifier simplifier(params.simplifyContentRatio);
                content->accept(simplifier);
            }

            std::ostringstream glbStream(std::ios::out | std::ios::binary);
            bool ok = osgVerse::saveGltf2(*content, glbStream, outputDir,
                                          "IncludeFile", true, false /* keep Z-up coords */);
            if (!ok)
            { OSG_WARN << "[Save3dtiles] GLB export failed for " << tilePath << std::endl; return ""; }

            std::string glb = glbStream.str();
            std::string b3dm;
            wrapGlbAsB3dm(glb, b3dm);
            std::ofstream out(b3dmPath.c_str(), std::ios::out | std::ios::binary);
            if (!out) { OSG_WARN << "[Save3dtiles] Cannot write " << b3dmPath << std::endl; return ""; }
            out.write(&b3dm[0], b3dm.size()); out.close();
            return uriName;
        }
    }
}

namespace osgVerse
{
    struct TileInfo
    {
        std::string contentUri;              // content URI relative to the tileset dir ("" if none)
        osg::BoundingBox box;                // local bounding box of this tile's own content
        std::vector<TileInfo*> children;
        float geometricError;
        TileInfo() : geometricError(0.f) {}
        ~TileInfo() { for (size_t i = 0; i < children.size(); ++i) delete children[i]; }
    };

    /* Recursively process a PagedLOD pyramid: stream every tile file, write b3dm
       contents immediately and keep only boxes / URIs in the tileset tree. */
    static TileInfo* processTileFile(const std::string& relPath, const std::string& baseDir,
                                     const std::string& outputDir,
                                     const SaveScene3dtiles::Parameters& params)
    {
        std::string fullPath = osgDB::concatPaths(baseDir, relPath);
        if (!osgDB::fileExists(fullPath))
        { OSG_WARN << "[Save3dtiles] Missing tile file: " << fullPath << std::endl; return NULL; }
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fullPath);
        if (!node.valid()) return NULL;

        TileInfo* info = new TileInfo;
        osg::ref_ptr<osg::Geode> content = new osg::Geode;
        if (params.format == SaveScene3dtiles::B3DM_CONTENT)
        {
            TileUtils::TileGeometryCollector collector;
            node->accept(collector);
            for (size_t i = 0; i < collector.geometries.size(); ++i)
                content->addDrawable(collector.geometries[i]);
        }
        else
        {   // OSGB content: reference the original file, no geometry conversion
            info->contentUri = TileUtils::makeRelativeUri(fullPath, outputDir);
            const osg::BoundingSphere& bs = node->getBound();
            if (bs.valid())
                info->box.expandBy(osg::BoundingBox(
                    bs.center() - osg::Vec3(bs.radius(), bs.radius(), bs.radius()),
                    bs.center() + osg::Vec3(bs.radius(), bs.radius(), bs.radius())));
        }

        if (params.format == SaveScene3dtiles::B3DM_CONTENT &&
            content->getNumDrawables() > 0)
        {
            info->contentUri = TileUtils::writeB3dmContent(content.get(), relPath, outputDir, params);
            // Compute the bound defensively, drawable by drawable
            osg::BoundingSphere bs;
            for (unsigned int d = 0; d < content->getNumDrawables(); ++d)
            {
                osg::Geometry* geom = dynamic_cast<osg::Geometry*>(content->getDrawable(d));
                if (!geom) continue;
                osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
                if (!va || va->empty()) continue;
                osg::BoundingBox bb;
                for (size_t v = 0; v < va->size(); ++v) bb.expandBy((*va)[v]);
                if (bb.valid()) bs.expandBy(bb);
            }
            if (bs.valid())
                info->box.expandBy(osg::BoundingBox(
                    bs.center() - osg::Vec3(bs.radius(), bs.radius(), bs.radius()),
                    bs.center() + osg::Vec3(bs.radius(), bs.radius(), bs.radius())));
        }
        else if (params.format == SaveScene3dtiles::B3DM_CONTENT)
        {
            // Gaussian-only or empty tile: fall back to the node bound (inline content)
            const osg::BoundingSphere& bs = node->getBound();
            if (bs.valid())
                info->box.expandBy(osg::BoundingBox(
                    bs.center() - osg::Vec3(bs.radius(), bs.radius(), bs.radius()),
                    bs.center() + osg::Vec3(bs.radius(), bs.radius(), bs.radius())));
        }

        osg::PagedLOD* plod = dynamic_cast<osg::PagedLOD*>(node.get());
        if (plod)
        {
            for (unsigned int i = 0; i < plod->getNumFileNames(); ++i)
            {
                std::string fileName = plod->getFileName(i);
                if (fileName.empty() || i == 0) continue;
                TileInfo* child = processTileFile(fileName, baseDir, outputDir, params);
                if (child) info->children.push_back(child);
            }
        }

        // Free the tile content before moving on (streaming)
        content = NULL;
        node = NULL;
        return info;
    }

    static void computeError(TileInfo* info, float geScale)
    {
        float maxChildGe = 0.f;
        for (size_t i = 0; i < info->children.size(); ++i)
        {
            computeError(info->children[i], geScale);
            info->box.expandBy(info->children[i]->box);  // parent covers its subtree
            maxChildGe = std::max(maxChildGe, info->children[i]->geometricError);
        }
        float ownGe = geScale * TileUtils::getExtentOfBox(info->box);
        info->geometricError = std::max(ownGe, maxChildGe * 2.0f);
    }

    static picojson::value encodeTileJson(const TileInfo* info,
                                          const SaveScene3dtiles::Parameters& params)
    {
        picojson::object obj;
        // Guard against NaN/Inf (picojson throws std::overflow_error for them)
        auto finiteOr = [](float v, float fallback)
        { return std::isfinite(v) ? v : fallback; };
        osg::BoundingBox box = info->box;
        if (!box.valid())
        { box.set(osg::Vec3(-1.f, -1.f, -1.f), osg::Vec3(1.f, 1.f, 1.f)); }
        osg::Vec3 c(finiteOr(box.center().x(), 0.f), finiteOr(box.center().y(), 0.f),
                    finiteOr(box.center().z(), 0.f));
        osg::Vec3 h(finiteOr((box.xMax() - box.xMin()) * 0.5f, 1.f),
                    finiteOr((box.yMax() - box.yMin()) * 0.5f, 1.f),
                    finiteOr((box.zMax() - box.zMin()) * 0.5f, 1.f));
        picojson::array bv(12);
        bv[0] = picojson::value((double)c.x()); bv[1] = picojson::value((double)c.y());
        bv[2] = picojson::value((double)c.z());
        bv[3] = picojson::value((double)h.x()); bv[4] = picojson::value(0.0); bv[5] = picojson::value(0.0);
        bv[6] = picojson::value(0.0); bv[7] = picojson::value((double)h.y()); bv[8] = picojson::value(0.0);
        bv[9] = picojson::value(0.0); bv[10] = picojson::value(0.0); bv[11] = picojson::value((double)h.z());
        picojson::object bvObj; bvObj["box"] = picojson::value(bv);
        obj["boundingVolume"] = picojson::value(bvObj);
        obj["geometricError"] = picojson::value((double)info->geometricError);
        if (!info->contentUri.empty())
        {
            picojson::object contentObj;
            contentObj["uri"] = picojson::value(info->contentUri);
            obj["content"] = picojson::value(contentObj);
        }

        picojson::array children;
        for (size_t i = 0; i < info->children.size(); ++i)
            children.push_back(encodeTileJson(info->children[i], params));
        if (!children.empty()) obj["children"] = picojson::value(children);
        return picojson::value(obj);
    }
}

namespace osgVerse
{
    SaveScene3dtiles::SaveScene3dtiles() : _numTiles(0) {}
    SaveScene3dtiles::~SaveScene3dtiles() {}

    bool SaveScene3dtiles::run(const std::string& rootTileFile, const std::string& outputDir)
    {
        std::vector<std::string> roots(1, rootTileFile);
        return run(roots, outputDir);
    }

    bool SaveScene3dtiles::run(const std::vector<std::string>& rootTileFiles,
                               const std::string& outputDir)
    {
        try
        {
        if (rootTileFiles.empty())
        { OSG_WARN << "[Save3dtiles] No root tile given" << std::endl; return false; }
        for (size_t i = 0; i < rootTileFiles.size(); ++i)
        {
            if (!osgDB::fileExists(rootTileFiles[i]))
            {
                OSG_WARN << "[Save3dtiles] Root tile not found: " << rootTileFiles[i]
                         << std::endl;
                return false;
            }
        }
        if (!outputDir.empty() && !osgDB::fileExists(outputDir)) osgDB::makeDirectory(outputDir);
        _tilesetFileName = osgDB::concatPaths(outputDir, "tileset.json");

        // Process every root pyramid (streaming, one at a time)
        std::vector<std::unique_ptr<TileInfo>> rootInfos;
        for (size_t i = 0; i < rootTileFiles.size(); ++i)
        {
            std::string baseDir = osgDB::getFilePath(rootTileFiles[i]);
            rootInfos.push_back(std::unique_ptr<TileInfo>(processTileFile(
                osgDB::getSimpleFileName(rootTileFiles[i]), baseDir, outputDir, _params)));
            if (!rootInfos.back()) return false;
            computeError(rootInfos.back().get(), _params.geometricErrorScale);
        }

        _numTiles = 0;
        std::function<void(TileInfo*)> countTiles = [&](TileInfo* t)
        { _numTiles++; for (size_t i = 0; i < t->children.size(); ++i) countTiles(t->children[i]); };
        for (size_t i = 0; i < rootInfos.size(); ++i) countTiles(rootInfos[i].get());

        picojson::object asset;
        asset["version"] = picojson::value("1.0");
        asset["gltfUpAxis"] = picojson::value("Z");
        asset["generator"] = picojson::value("osgVerse::SaveScene3dtiles");
        picojson::object tilesetObj;
        tilesetObj["asset"] = picojson::value(asset);
        tilesetObj["refine"] = picojson::value("REPLACE");

        if (rootInfos.size() == 1)
        {
            tilesetObj["geometricError"] =
                picojson::value((double)(rootInfos[0]->geometricError * 2.0f));
            tilesetObj["root"] = encodeTileJson(rootInfos[0].get(), _params);
        }
        else
        {   // Virtual tileset root: covers all root pyramids, references them as children
            osg::BoundingBox rootBox;
            float maxRootGe = 0.f;
            for (size_t i = 0; i < rootInfos.size(); ++i)
            {
                rootBox.expandBy(rootInfos[i]->box);
                maxRootGe = std::max(maxRootGe, rootInfos[i]->geometricError);
            }
            TileInfo virtualRoot;
            virtualRoot.box = rootBox;
            virtualRoot.geometricError = maxRootGe * 2.f;
            virtualRoot.children.resize(rootInfos.size());
            for (size_t i = 0; i < rootInfos.size(); ++i)
                virtualRoot.children[i] = rootInfos[i].get();
            tilesetObj["geometricError"] =
                picojson::value((double)(virtualRoot.geometricError * 2.0f));
            tilesetObj["root"] = encodeTileJson(&virtualRoot, _params);
            virtualRoot.children.clear();  // ownership stays with rootInfos
        }

        if (_params.hasOrigin)
        {
            std::vector<double> t = TileUtils::enuToEcefColumnMajor(
                _params.lonDeg, _params.latDeg, _params.heightM);
            picojson::array m(16);
            for (int i = 0; i < 16; ++i) m[i] = picojson::value(t[i]);
            tilesetObj["root"].get<picojson::object>()["transform"] = picojson::value(m);
        }

        std::ofstream out(_tilesetFileName.c_str(), std::ios::out);
        if (!out) { OSG_WARN << "[Save3dtiles] Cannot write " << _tilesetFileName << std::endl; return false; }
        out << picojson::value(tilesetObj).serialize(); out.close();
        return true;
        }
        catch (const std::exception& e)
        {
            OSG_WARN << "[Save3dtiles] Exception [" << typeid(e).name() << "]: " << e.what()
                     << std::endl;
            return false;
        }
        catch (...)
        { OSG_WARN << "[Save3dtiles] Unknown exception" << std::endl; return false; }
    }
}
