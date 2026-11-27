#include <osg/io_utils>
#include <osg/ValueObject>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/CoordinateSystemNode>
#include <osg/MatrixTransform>
#include <osg/ProxyNode>
#include <osg/PagedLOD>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>

#include "3rdparty/rapidxml/rapidxml.hpp"
#include "3rdparty/picojson.h"
#include "pipeline/Global.h"
#include "readerwriter/Utilities.h"
#include <modeling/GaussianGeometry.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <limits.h>
#define WRITE_TO_OSG 0

namespace
{
    static std::vector<std::string> split(const std::string& src, const char* seperator, bool ignoreEmpty)
    {
        std::vector<std::string> slist;
        std::string sep = (seperator == NULL) ? " " : std::string(seperator);
        std::string::size_type start = src.find_first_not_of(sep);
        while (start != std::string::npos)
        {
            std::string::size_type end = src.find_first_of(sep, start);
            if (end != std::string::npos)
            {
                slist.push_back(std::string(src, start, end - start));
                if (ignoreEmpty) start = src.find_first_not_of(sep, end);
                else start = end + 1;
            }
            else
            {
                slist.push_back(std::string(src, start, src.size() - start));
                start = end;
            }
        }
        return slist;
    }

    inline double computeSwitchPixels(double radius, double geometricError, double sse)
    {
        if (!std::isfinite(radius) || !std::isfinite(geometricError) ||
            !std::isfinite(sse) || !(radius > 0.0) || !(geometricError > 0.0) || !(sse > 0.0))
        { return 1.0; }

        const double result = 2.0 * radius * sse / geometricError;
        if (!std::isfinite(result)) return 1.0; else if (result < 1.0) return 1.0;
        return result > static_cast<double>(FLT_MAX) ? static_cast<double>(FLT_MAX) : result;
    }

    /* Collect geometries of a decoded GLB together with their batch id. The batch id
       is written by osgVerse::SaveScene3dtiles into the glTF node extras and reaches
       OSG as a node description; the traversal order is the fallback. */
    struct BatchGeometryCollector : public osg::NodeVisitor
    {
        BatchGeometryCollector() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                                   currentBatch(-1) {}

        void apply(osg::Geode& geode) override
        {
            const int previous = currentBatch; _geodes.push_back(&geode);
            for (unsigned int i = 0; i < geode.getNumDescriptions(); ++i)
            {
                picojson::value extra;
                if (!picojson::parse(extra, geode.getDescription(i)).empty()) continue;
                if (!extra.is<picojson::object>() || !extra.contains("batchId")) continue;
                picojson::value& id = extra.get("batchId");
                if (id.is<double>()) { currentBatch = (int)id.get<double>(); break; }
            }
            traverse(geode);
            _geodes.pop_back(); currentBatch = previous;
        }

        void apply(osg::Geometry& geom) override
        {
            if (dynamic_cast<osgVerse::GaussianGeometry*>(&geom)) return;
            geometries.push_back(&geom);
            owners.push_back(_geodes.empty() ? NULL : _geodes.back());
            batchIds.push_back(currentBatch);
        }

        std::vector<osg::Geometry*> geometries;
        std::vector<osg::Geode*> owners;
        std::vector<int> batchIds;
        std::vector<osg::Geode*> _geodes;
        int currentBatch;
    };

    /* Attach the b3dm batch table ("user_data": [{}, {}, ...]) to the decoded nodes:
       MetadataJSON + BatchId user values on the geometry and its Geode, plus a
       description on the Geode so the viewer Inspector lists it right away. */
    static void assignBatchMetadata(osg::Node* root, const std::string& batchTable)
    {
        if (!root || batchTable.empty()) return;
        picojson::value table;
        if (!picojson::parse(table, batchTable).empty() || !table.is<picojson::object>()) return;
        if (!table.contains("user_data")) return;
        picojson::value& entries = table.get("user_data");
        if (!entries.is<picojson::array>()) return;
        picojson::array& array = entries.get<picojson::array>();

        BatchGeometryCollector collector; root->accept(collector);
        for (size_t i = 0; i < collector.geometries.size(); ++i)
        {
            int batchId = collector.batchIds[i];
            if (batchId < 0 || batchId >= (int)array.size()) batchId = (int)i;
            if (batchId < 0 || batchId >= (int)array.size()) continue;

            const picojson::value& entry = array[batchId];
            const std::string text = entry.serialize();
            osg::Geometry* geom = collector.geometries[i];
            osg::Geode* owner = collector.owners[i];
            geom->setUserValue("BatchId", batchId);
            geom->setUserValue("MetadataJSON", text);
            if (owner)
            {
                owner->setUserValue("BatchId", batchId);
                owner->setUserValue("MetadataJSON", text);
                owner->addDescription(text);
            }

            if (!entry.is<picojson::object>()) continue;
            const picojson::object& object = entry.get<picojson::object>();
            for (picojson::object::const_iterator itr = object.begin(); itr != object.end(); ++itr)
            {   // flatten scalar fields (guid/name/category/...) for quick inspection
                if (itr->second.is<std::string>())
                {
                    geom->setUserValue(itr->first, itr->second.get<std::string>());
                    if (owner) owner->setUserValue(itr->first, itr->second.get<std::string>());
                }
                else if (itr->second.is<bool>())
                {
                    geom->setUserValue(itr->first, itr->second.get<bool>());
                    if (owner) owner->setUserValue(itr->first, itr->second.get<bool>());
                }
                else if (itr->second.is<double>())
                {
                    geom->setUserValue(itr->first, itr->second.get<double>());
                    if (owner) owner->setUserValue(itr->first, itr->second.get<double>());
                }
            }

            // Flatten nested property sets too ("Pset.Property" user values), so the
            // viewer Inspector lists the BIM properties without the BIM library.
            picojson::object::const_iterator properties = object.find("properties");
            if (properties == object.end() || !properties->second.is<picojson::object>())
                continue;
            const picojson::object& sets = properties->second.get<picojson::object>();
            int propertyCount = 0;
            for (picojson::object::const_iterator s = sets.begin();
                 s != sets.end() && propertyCount < 64; ++s)
            {
                if (!s->second.is<picojson::object>()) continue;
                const picojson::object& items = s->second.get<picojson::object>();
                for (picojson::object::const_iterator p = items.begin();
                     p != items.end() && propertyCount < 64; ++p)
                {
                    std::string value; std::ostringstream os;
                    if (p->second.is<std::string>()) value = p->second.get<std::string>();
                    else if (p->second.is<bool>()) value = p->second.get<bool>() ? "true" : "false";
                    else if (p->second.is<double>())
                    { os << p->second.get<double>(); value = os.str(); }
                    else if (p->second.is<picojson::object>())
                    {   // {"value": ..., "unit": "..."}
                        const picojson::object& v = p->second.get<picojson::object>();
                        picojson::object::const_iterator it = v.find("value");
                        if (it != v.end() && it->second.is<std::string>())
                            value = it->second.get<std::string>();
                        else if (it != v.end() && it->second.is<double>())
                        { os << it->second.get<double>(); value = os.str(); }
                        it = v.find("unit");
                        if (it != v.end() && it->second.is<std::string>() && !value.empty())
                            value += " " + it->second.get<std::string>();
                    }
                    if (value.empty()) continue;
                    const std::string key = s->first + "." + p->first;
                    geom->setUserValue(key, value);
                    if (owner) owner->setUserValue(key, value);
                    propertyCount++;
                }
            }
        }
    }
}

// OSGB:    osgviewer G:\OsgData\metadata.xml.verse_tiles
// OSGB:    osgviewer G:\OsgData\Data.verse_tiles
// 3DTILES: osgviewer G:\3DTilesData\tileset.json.verse_tiles
// 3DTILES: osgviewer https://earthsdk.com/v/last/Apps/assets/dayanta/tileset.json.verse_web -O "Extension=verse_tiles"
// Folder:  osgviewer G:\FolderOfIVEs.verse_tiles
class ReaderWriter3dtiles : public osgDB::ReaderWriter
{
public:
    ReaderWriter3dtiles() : _maxScreenSpaceError(16.0)
    {
        _ellipsoid = new osg::EllipsoidModel;
        supportsExtension("verse_tiles", "Pseudo file extension");
        supportsExtension("xml", "coordinate file of ContextCapture (metadata.xml)");
        supportsExtension("json", "Decription file of 3dtiles");
        supportsExtension("children", "Internal use of 3dtiles' <children> tag");
        supportsOption("UsePixelsOnScreen", "Use pixels-on-screen to switch between LOD children. Default: 1");
    }

    virtual const char* className() const
    {
        return "[osgVerse] Osgb and Cesium-3dtiles Reader";
    }

    virtual ReadResult readNode(const std::string& path, const osgDB::Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (ext.empty()) return createFromFolder(fileName);
        else if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<Options> localOptions = NULL;
        if (options) localOptions = options->cloneOptions();
        else localOptions = new osgDB::Options();

        localOptions->setPluginStringData("prefix", osgDB::getFilePath(path));
        if (ext == "children" && options)
        {
            picojson::value children;
            std::string err = picojson::parse(children, localOptions->getOptionString());
            if (err.empty() && children.is<picojson::array>())
                return createTileChildren(children.get<picojson::array>(),
                                          osgDB::getStrippedName(fileName), localOptions.get());
            else
                OSG_WARN << "[ReaderWriter3dtiles] Failed to parse from "
                         << options->getOptionString() << ": " << err << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }
        else
        {
            std::ifstream fin(fileName.c_str(), std::ios::in | std::ios::binary);
            localOptions->setPluginStringData("simple_name", osgDB::getStrippedName(fileName));
            localOptions->setPluginStringData("extension", ext);
            return (!fin) ? ReadResult::FILE_NOT_FOUND : readNode(fin, localOptions.get());
        }
    }

    virtual ReadResult readNode(std::istream& fin, const osgDB::Options* options) const
    {
        std::string ext = options ? options->getPluginStringData("extension") : "";
        std::string prefix = options ? options->getPluginStringData("prefix") : "";
        if (ext == "b3dm")
        {   // Batched 3D model: strip the container and delegate the GLB body to the gltf reader
            std::string magic(4, '0'); unsigned int v = 0, len = 0, ftJson = 0, ftBin = 0, btJson = 0, btBin = 0;
            fin.read(&magic[0], 4); fin.read((char*)&v, 4); fin.read((char*)&len, 4);
            fin.read((char*)&ftJson, 4); fin.read((char*)&ftBin, 4);
            fin.read((char*)&btJson, 4); fin.read((char*)&btBin, 4);
            if (magic != "b3dm") return ReadResult::ERROR_IN_READING_FILE;
            std::string featureTable, batchTable;
            if (ftJson > 0) { featureTable.resize(ftJson); fin.read(&featureTable[0], ftJson); }
            if (ftBin > 0) fin.seekg(ftBin, std::ios::cur);
            if (btJson > 0) { batchTable.resize(btJson); fin.read(&batchTable[0], btJson); }
            if (btBin > 0) fin.seekg(btBin, std::ios::cur);

            std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
            ss << fin.rdbuf(); ss.seekg(0, std::ios::beg);

            osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension("glb");
            if (!rw) rw = osgDB::Registry::instance()->getReaderWriterForExtension("verse_gltf");
            if (!rw) rw = osgDB::Registry::instance()->getReaderWriterForExtension("gltf");
            if (!rw) return ReadResult::ERROR_IN_READING_FILE;
            osg::ref_ptr<osgDB::Options> opt = options ? options->cloneOptions() : new osgDB::Options;
            if (opt->getPluginStringData("filename").empty())
                opt->setPluginStringData("filename", "tile.glb");  // force binary GLB parsing
            osgDB::ReaderWriter::ReadResult rr = rw->readNode(ss, opt.get());
            osg::Node* node = rr.takeNode();
            if (node && !batchTable.empty())
            {
                assignBatchMetadata(node, batchTable);
                OSG_INFO << "[ReaderWriter3dtiles] b3dm batch table applied ("
                         << batchTable.size() << " bytes)" << std::endl;
            }
            if (node)
            {
                const osg::BoundingSphere& bs = node->getBound();
                OSG_INFO << "[ReaderWriter3dtiles] b3dm content bound: center = " << bs.center()
                         << ", radius = " << bs.radius() << std::endl;
            }
            return node ? node : ReadResult(osgDB::ReaderWriter::ReadResult::ERROR_IN_READING_FILE);
        }

        if (ext == "xml")
        {
            std::string xml_contents((std::istreambuf_iterator<char>(fin)),
                                     std::istreambuf_iterator<char>());
            rapidxml::xml_document<> doc;
            doc.parse<rapidxml::parse_default>((char*)xml_contents.data());

            rapidxml::xml_node<>* root = doc.first_node("ModelMetadata");
            if (root != NULL)
            {
                rapidxml::xml_node<>* srs = root->first_node("SRS");
                rapidxml::xml_node<>* origin = root->first_node("SRSOrigin");
                return createFromMetadata(
                    prefix, srs ? srs->value() : NULL, origin ? origin->value() : NULL);
            }
            else
                return ReadResult::ERROR_IN_READING_FILE;
        }

        picojson::value document; std::string err = picojson::parse(document, fin);
        osg::ref_ptr<osgDB::Options> opt = const_cast<osgDB::Options*>(options);
        if (err.empty())
        {
            picojson::value& asset = document.get("asset"); bool yAxisUp = true;
            if (asset.is<picojson::object>() && asset.contains("gltfUpAxis"))
            {
                picojson::value& upAxis = asset.get("gltfUpAxis");
                std::string val = upAxis.is<std::string>() ? upAxis.get<std::string>() : "";
                if (val == "Z" || val == "z")
                {
                    if (!opt) opt = new osgDB::Options;
                    opt->setPluginStringData("UpAxis", "1"); yAxisUp = false;
                }
            }

            picojson::value& root = document.get("root");
            if (root.is<picojson::object>())
            {
                std::string name = opt.valid() ? opt->getPluginStringData("simple_name") : "";
                osg::ref_ptr<osg::Node> node = createTile(root, prefix, name, "", opt.get());
                if (node.valid())
                {
                    std::string sub_tile = opt.valid() ? opt->getPluginStringData("sub_tile") : "";
                    if (yAxisUp && sub_tile.empty())  // no sub_tile, it should be root
                    {
                        // FIXME: any more transformations?
                    }
#if WRITE_TO_OSG
                    osgDB::writeNodeFile(*node, prefix + "/root.osgt");
#endif
                    return node.get();
                }
            }
            else
                OSG_WARN << "[ReaderWriter3dtiles] Bad <root> type" << std::endl;
        }
        else
            OSG_WARN << "[ReaderWriter3dtiles] Failed to parse JSON: " << err << std::endl;
        return ReadResult::ERROR_IN_READING_FILE;
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_tiles");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getFileExtension(fileName);
        }
        return fileName;
    }

    osg::Node* createFromMetadata(const std::string& prefix, char* srs, char* origin) const
    {
        std::string dataFolder = prefix + "/Data/";
        osg::ref_ptr<osg::Node> tileGroup = createFromFolder(dataFolder);
        if (origin != NULL)
        {
            std::vector<std::string> coords; osgDB::split(origin, coords, ',');
            if (coords.size() > 2)
            {
                osg::Vec3d center(std::atof(coords[0].data()), std::atof(coords[1].data()),
                                  std::atof(coords[2].data()));
                tileGroup->setUserValue("SRSOrigin", center);
            }
        }
        if (srs != NULL) tileGroup->setUserValue("SRS", std::string(srs));
        return tileGroup.release();
    }

    osg::Node* createFromFolder(const std::string& prefix) const
    {
        osg::ref_ptr<osg::Group> group = new osg::Group;
        osgDB::DirectoryContents tiles = osgDB::getDirectoryContents(prefix);
        for (size_t i = 0; i < tiles.size(); ++i)
        {
            const std::string& tName = tiles[i];
            if (tName.empty() || tName[0] == '.') continue;

            std::string ext = osgDB::getFileExtension(tName);
            if (ext.empty())
            {
                std::string file = prefix + "/" + tName + "/" + tName + ".osgb";
                osg::ref_ptr<osg::ProxyNode> tileProxy = new osg::ProxyNode;
                tileProxy->setFileName(0, file); group->addChild(tileProxy.get());
            }
            else
            {
                if (group->getNumChildren() > 0 &&
                    osgDB::Registry::instance()->getReaderWriterForExtension(ext))
                {
                    osg::ref_ptr<osg::ProxyNode> tileProxy = new osg::ProxyNode;
                    tileProxy->setFileName(0, prefix + "/" + tName);
                    group->addChild(tileProxy.get());
                }
                else
                {
                    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(prefix + "/" + tName);
                    if (node.valid()) group->addChild(node.get());
                }
            }
        }
        return group.release();
    }
    
    osg::Node* createTileChildren(picojson::array& children, const std::string& name,
                                  const osgDB::Options* localOptions) const
    {
        osg::ref_ptr<osgDB::Options> opt = localOptions ? localOptions->cloneOptions() : new osgDB::Options;
        std::string refine = localOptions->getPluginStringData("refinement");
        std::string prefix = localOptions->getPluginStringData("prefix");

        osg::Group* group = new osg::Group; group->setName("TileGroup:" + name);
        for (size_t i = 0; i < children.size(); ++i)
        {
            osg::ref_ptr<osg::Node> child = createTile(
                children[i], prefix, name + "," + std::to_string(i), refine, opt.get());
            if (child.valid()) group->addChild(child.get());
        }

        if (group->getNumChildren() == 0)
        {
            std::string fallback = localOptions->getPluginStringData("fallback");
            if (!fallback.empty()) group->addChild(osgDB::readNodeFile(fallback, opt.get()));
        }
#if WRITE_TO_OSG
        osgDB::writeNodeFile(*group, prefix + "/" + name + ".osgt");
#endif
        return group;
    }

    osg::Node* createTile(picojson::value& root, const std::string& prefix, const std::string& name,
                          const std::string& parentRefine, const osgDB::Options* options) const
    {
        picojson::value& bound = root.get("boundingVolume");
        picojson::value& content = root.get("content");
        picojson::value& rangeV = root.get("geometricError");
        picojson::value& rangeSt = root.get("refine");
        picojson::value& children = root.get("children");
        picojson::value& trans = root.get("transform");
        osg::ref_ptr<osgDB::Options> opt = options ? options->cloneOptions() : new osgDB::Options;
        opt->setPluginStringData("sub_tile", name);

        double geometricError = rangeV.is<double>() ? rangeV.get<double>() : 0.0;
        double sseDenominator = 0.5629, height = 1080.0; // FIXME
        double range = geometricError, sse = _maxScreenSpaceError;
        std::string sseStr = options ? options->getPluginStringData("MaxScreenSpaceError") : "";
        if (!sseStr.empty() && atof(sseStr.c_str()) > 0.0) sse = atof(sseStr.c_str());
        if (range < 0.0 || range > 99999.0) range = FLT_MAX;  // invalid range
        range = (range * height) / (sse * sseDenominator);

        bool isAbsoluteBound = false;  // FIXME: how to handle <region>?
        osg::BoundingSphered bs = getBoundingSphere(bound, isAbsoluteBound);
        std::string st = rangeSt.is<std::string>() ? rangeSt.get<std::string>() : "";
        if (st.empty()) st = parentRefine;

        osg::ref_ptr<osg::Node> tile = createTile(
            content, children, bs, geometricError, range, sse, st, prefix, name, opt.get(), isAbsoluteBound);
        if (trans.is<picojson::array>())
        {
            picojson::array& tArray = trans.get<picojson::array>();
            osg::MatrixTransform* mt = new osg::MatrixTransform; double m[16];
            for (int i = 0; i < 16; ++i)
            {
                picojson::value& v = tArray.at(i);
                if (v.is<double>()) m[i] = v.get<double>();
            }
            mt->setMatrix(osg::Matrix(m)); mt->setName("TileTransform");
            mt->addChild(tile.get()); return mt;
        }
        else return tile.release();
    }

    osg::Node* createTile(picojson::value& content, picojson::value& children, const osg::BoundingSphered& bound,
                          double geometricError, double range, double sse, const std::string& st, const std::string& prefix,
                          const std::string& name, const osgDB::Options* options, bool absBound) const
    {
        std::string uri = (content.is<picojson::object>() && content.contains("uri"))
                         ? content.get("uri").to_str() : "";
        if (uri.empty())
        {
            uri = (content.is<picojson::object>() && content.contains("url"))
                ? content.get("url").to_str() : "";
        }
        uri = osgVerse::WebAuxiliary::urlDecode(uri);  // some data converted from CesiumLab may have encoded characters...

        std::string ext(osgDB::getFileExtension(uri)), sep(1, osgDB::getNativePathSeparator());
        if (!uri.empty() && !osgDB::isAbsolutePath(uri) && osgDB::getServerProtocol(uri).empty())
        {
            if (osgDB::getServerProtocol(prefix) != "") uri = prefix + "/" + uri;
            else if (!prefix.empty()) uri = prefix + sep + uri;
        }

        bool additive = (st == "ADD" || st == "add");
        if (children.is<picojson::array>())
        {
            // Put <children> to a virtual file with options to fit OSG's LOD structure
            osgDB::StringList parts; osgDB::split(name, parts, '-');
            std::string childPseudoFile = name + "-" + std::to_string(parts.size()) + ".children.verse_tiles";

            osgDB::Options* childOpt = options ? options->cloneOptions() : new osgDB::Options;
            childOpt->setOptionString(children.serialize());
            childOpt->setPluginStringData("fallback", uri + (ext == "json" || ext == "b3dm" ? ".verse_tiles" : ".verse_gltf"));
            childOpt->setPluginStringData("refinement", st);

            // Create the rough level node
            osg::ref_ptr<osg::Node> child0;
            if (ext == "json" || ext == "b3dm")
                child0 = osgDB::readNodeFile(uri + ".verse_tiles", options);
            else if (ext == "osgb" || ext == "osg")
                child0 = osgDB::readNodeFile(uri, options);  // osgVerse-native tile content
            else if (!ext.empty()) child0 = osgDB::readNodeFile(uri + ".verse_gltf", options);
            else return osgDB::readNodeFile(prefix + sep + childPseudoFile, childOpt);

            // Create PagedLOD and add the rough level first
            osg::PagedLOD* plod = new osg::PagedLOD;
            plod->setName("TileLod:" + name); plod->setDatabasePath(prefix);
            plod->addChild(child0.valid() ? child0.get() : new osg::Node);
            if (!child0 && !uri.empty())
            {
                OSG_WARN << "[ReaderWriter3dtiles] Missing rough-level child: "
                         << uri << ", result will be lack of certain tiles" << std::endl;
                plod->getChild(0)->setName(uri);
            }

            // Add <children> as the refined level of PagedLOD
            plod->setDatabaseOptions(childOpt);
            plod->setFileName(1, childPseudoFile);
            plod->setNumChildrenThatCannotBeExpired(1);
            plod->setMinimumExpiryTime(1, 30.0);

            /*if (child0.valid())
                std::cout << uri << ": CHILD = " << child0->getBound().center() << "; " << child0->getBound().radius()
                          << ";; REGION = " << bound.center() <<"; " << bound.radius() << "\n";
            else
                std::cout << uri << ": REGION = " << bound.center() << "; " << bound.radius() << "\n";*/
            if (child0.valid() && bound.valid())
            {
                const osg::BoundingSphere& childBs = child0->getBound();
                float diff = (childBs.center() - bound.center()).length();
                if (bound.radius() < diff)
                {
                    OSG_WARN << "[ReaderWriter3dtiles] Given bounding volume (center = " << bound.center() << ", r = "
                             << bound.radius() << ") is totally different with current child bound (center = " << childBs.center()
                             << ", r = " << childBs.radius() << "). Result may be unexpected." << std::endl;
                }
            }

            // Set correct children bounding sphere and ranges
            if (child0.valid())
            {   // FIXME: some <boundingVolume> too far away?
                plod->setCenterMode(osg::LOD::UNION_OF_BOUNDING_SPHERE_AND_USER_DEFINED);
                plod->setCenter(bound.center()); plod->setRadius(bound.radius());
            }
            else if (bound.valid())
            {   // FIXME: 'USER_DEFINED_CENTER' may clip sometimes?
                plod->setCenterMode(osg::LOD::UNION_OF_BOUNDING_SPHERE_AND_USER_DEFINED);
                plod->setCenter(bound.center()); plod->setRadius(bound.radius());
            }
            else
                OSG_WARN << "[ReaderWriter3dtiles] Missing <boundingVolume>?" << std::endl;

            std::string usePixels = options ? options->getPluginStringData("UsePixelsOnScreen") : "";
            if (usePixels.empty() || atoi(usePixels.c_str()) > 0)
            {
                //double switchPixels = osg::clampBetween((bound.radius() * 1873.0) / range, 5.0, 2000.0);
                double switchPixels = computeSwitchPixels(bound.radius(), geometricError, sse);
                plod->setRangeMode(osg::LOD::PIXEL_SIZE_ON_SCREEN);
                if (additive) plod->setRange(0, 0.0f, FLT_MAX);
                else plod->setRange(0, 0.0f, (float)switchPixels);
                plod->setRange(1, (float)switchPixels, FLT_MAX);
            }
            else
            {
                plod->setRangeMode(osg::LOD::DISTANCE_FROM_EYE_POINT);
                if (additive) plod->setRange(0, 0.0f, FLT_MAX);
                else plod->setRange(0, (float)range, FLT_MAX);
                plod->setRange(1, 0.0f, (float)range);
            }
            return plod;
        }
        else
        {
            if (ext.empty()) return new osg::Node;
            else if (ext == "json") return osgDB::readNodeFile(uri + ".verse_tiles", options);
            else return osgDB::readNodeFile(uri + ".verse_gltf", options);
        }
    }

    osg::BoundingSphered getBoundingSphere(picojson::value& bv, bool& absolutely) const
    {
        osg::BoundingSphered result; absolutely = false;
        if (bv.contains("box"))
        {
            picojson::value& bb = bv.get("box");
            if (bb.is<picojson::array>())
            {
                try
                {
                    picojson::array& bArray = bb.get<picojson::array>();
                    osg::Vec3d center(bArray.at(0).get<double>(), bArray.at(1).get<double>(),
                                      bArray.at(2).get<double>());
                    osg::Vec3d xWidth(bArray.at(3).get<double>(), bArray.at(4).get<double>(),
                                      bArray.at(5).get<double>());
                    osg::Vec3d yWidth(bArray.at(6).get<double>(), bArray.at(7).get<double>(),
                                      bArray.at(8).get<double>());
                    osg::Vec3d zWidth(bArray.at(9).get<double>(), bArray.at(10).get<double>(),
                                      bArray.at(11).get<double>());

                    // Enclose all 8 corners of the oriented box (center +/- each half-axis // vector combined)
                    for (int sx = -1; sx <= 1; sx += 2)
                        for (int sy = -1; sy <= 1; sy += 2)
                            for (int sz = -1; sz <= 1; sz += 2)
                                result.expandBy(center + xWidth * sx + yWidth * sy + zWidth * sz);
                    //result.expandBy(center); result.expandBy(center + xWidth);
                    //result.expandBy(center + yWidth); result.expandBy(center + zWidth);
                }
                catch (std::exception& e)
                { OSG_NOTICE << "[ReaderWriter3dtiles]" << e.what() << std::endl; }
            }
        }
        else if (bv.contains("sphere"))
        {
            picojson::value& bs = bv.get("sphere");
            if (bs.is<picojson::array>())
            {
                try
                {
                    picojson::array& bArray = bs.get<picojson::array>();
                    osg::Vec3d center(bArray.at(0).get<double>(), bArray.at(1).get<double>(),
                                      bArray.at(2).get<double>());
                    result = osg::BoundingSphered(center, bArray.at(3).get<double>());
                }
                catch (std::exception& e)
                { OSG_NOTICE << "[ReaderWriter3dtiles]" << e.what() << std::endl; }
            }
        }
        else if (bv.contains("region"))
        {
            picojson::value& br = bv.get("region");
            if (br.is<picojson::array>())
            {
                try
                {
                    picojson::array& bArray = br.get<picojson::array>();
                    double lng0 = bArray.at(0).get<double>(), lat0 = bArray.at(1).get<double>();
                    double lng1 = bArray.at(2).get<double>(), lat1 = bArray.at(3).get<double>();
                    double h0 = bArray.at(4).get<double>(), h1 = bArray.at(5).get<double>();
                    double x = 0.0, y = 0.0, z = 0.0; absolutely = true;
                    _ellipsoid->convertLatLongHeightToXYZ(lat0, lng0, h0, x, y, z);
                    result.expandBy(osg::Vec3d(x, z, -y));
                    _ellipsoid->convertLatLongHeightToXYZ(lat0, lng0, h1, x, y, z);
                    result.expandBy(osg::Vec3d(x, z, -y));
                    _ellipsoid->convertLatLongHeightToXYZ(lat1, lng1, h0, x, y, z);
                    result.expandBy(osg::Vec3d(x, z, -y));
                    _ellipsoid->convertLatLongHeightToXYZ(lat1, lng1, h1, x, y, z);
                    result.expandBy(osg::Vec3d(x, z, -y));
                }
                catch (std::exception& e)
                { OSG_NOTICE << "[ReaderWriter3dtiles]" << e.what() << std::endl; }
            }
        }
        else
            OSG_WARN << "[ReaderWriter3dtiles] Unknown tag in <boundingVolume>" << std::endl;
        return result;
    }

    osg::ref_ptr<osg::EllipsoidModel> _ellipsoid;
    double _maxScreenSpaceError;
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_tiles, ReaderWriter3dtiles)
