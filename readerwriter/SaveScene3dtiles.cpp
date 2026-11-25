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
                geometries.push_back(cloned.get());
            }

            osg::Matrix getCurrentMatrix() const
            { return _matrixStack.empty() ? osg::Matrix::identity() : _matrixStack.back(); }

            std::vector<osg::Geometry*> geometries;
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

        /* Write one tile's inline content as a b3dm file; returns the content URI or "". */
        static std::string writeB3dmContent(osg::Node* content, const std::string& tilePath,
                                            const std::string& outputDir,
                                            const SaveScene3dtiles::Parameters& params)
        {
            std::string uriName = osgDB::getNameLessExtension(osgDB::getSimpleFileName(tilePath)) + ".b3dm";
            std::string b3dmPath = osgDB::concatPaths(outputDir, uriName);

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
            std::string uri = fullPath;
            if (fullPath.size() > outputDir.size() &&
                fullPath.compare(0, outputDir.size(), outputDir) == 0)
                uri = fullPath.substr(outputDir.size() + 1);
            info->contentUri = uri;
        }

        if (params.format == SaveScene3dtiles::B3DM_CONTENT &&
            content->getNumDrawables() > 0)
        {
            info->contentUri = TileUtils::writeB3dmContent(content.get(), relPath, outputDir, params);
            const osg::BoundingSphere& bs = content->getBound();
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
        osg::Vec3 c = info->box.center();
        osg::Vec3 h((info->box.xMax() - info->box.xMin()) * 0.5f,
                    (info->box.yMax() - info->box.yMin()) * 0.5f,
                    (info->box.zMax() - info->box.zMin()) * 0.5f);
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
        if (!osgDB::fileExists(rootTileFile))
        { OSG_WARN << "[Save3dtiles] Root tile not found: " << rootTileFile << std::endl; return false; }
        std::string baseDir = osgDB::getFilePath(rootTileFile);
        if (!outputDir.empty() && !osgDB::fileExists(outputDir)) osgDB::makeDirectory(outputDir);
        _tilesetFileName = osgDB::concatPaths(outputDir, "tileset.json");

        std::unique_ptr<TileInfo> rootInfo(processTileFile(
            osgDB::getSimpleFileName(rootTileFile), baseDir, outputDir, _params));
        if (!rootInfo) return false;
        computeError(rootInfo.get(), _params.geometricErrorScale);

        _numTiles = 0;
        std::function<void(TileInfo*)> countTiles = [&](TileInfo* t)
        { _numTiles++; for (size_t i = 0; i < t->children.size(); ++i) countTiles(t->children[i]); };
        countTiles(rootInfo.get());

        picojson::object asset;
        asset["version"] = picojson::value("1.0");
        asset["gltfUpAxis"] = picojson::value("Z");
        asset["generator"] = picojson::value("osgVerse::SaveScene3dtiles");
        picojson::object tilesetObj;
        tilesetObj["asset"] = picojson::value(asset);
        tilesetObj["refine"] = picojson::value("REPLACE");
        tilesetObj["geometricError"] = picojson::value((double)(rootInfo->geometricError * 2.0f));
        tilesetObj["root"] = encodeTileJson(rootInfo.get(), _params);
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
}
