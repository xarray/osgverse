/* Paging LOD tools: create, verify and optimize tiled osgb datasets.

   This single executable groups all paging-LOD utilities; run it with --help
   to get the complete option list (the usage text is registered through
   osg::ArgumentParser / osg::ApplicationUsage):

     paging_lod_test create <input_model> <output_dir> [options]
     paging_lod_test gaussian <input_splats> <output_dir> [options]
     paging_lod_test vector <input_features> <output_dir> [options]
     paging_lod_test verify <tile_dir> [root_name]
     paging_lod_test verify-gaussian <tile_dir> [root_name]
     paging_lod_test adj  <src_dir> <dst_dir> [options]
     paging_lod_test top  <src_dir> <dst_dir> [options]
     paging_lod_test opt  <src_prefix> <db_base> <root_file>
     paging_lod_test opt-single <file> [output_extension]
     paging_lod_test archive <input_model> <archive_file>
     paging_lod_test view <files...>        (also the default when no command is given)

   Run `paging_lod_test --help` for the detailed description of every command.
*/

#include <osg/io_utils>
#include <osg/ValueObject>
#include <osg/MatrixTransform>
#include <osg/PagedLOD>
#include <osg/ApplicationUsage>
#include <osgDB/Archive>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgGA/TrackballManipulator>
#include <osgGA/StateSetManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <iostream>
#include <sstream>
#include <thread>
#include <functional>
#include <algorithm>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <set>
#include <map>
#include <fstream>
#include <cstring>
#include <cctype>
#include <clocale>
#include <ghc/filesystem.hpp>
#include <nanoid/nanoid.h>
#include <3rdparty/picojson.h>

#include <VerseCommon.h>
#include <pipeline/Global.h>
#include <pipeline/Utilities.h>
#include <modeling/GaussianGeometry.h>
#include <readerwriter/DatabasePager.h>
#include <readerwriter/Utilities.h>
#include <readerwriter/OsgbTileOptimizer.h>
#include <readerwriter/OsgbTileCreator.h>
#include <readerwriter/GaussianTileCreator.h>
#include <readerwriter/VectorTileCreator.h>
#include <readerwriter/SaveScene3dtiles.h>
#include <readerwriter/DracoProcessor.h>
#include <readerwriter/LoadTextureKTX.h>

#include <wrappers/Export.h>
#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif

#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

namespace
{

/* --------------------------- shared helpers ------------------------------- */

class ThreadPool
{
public:
    ThreadPool(size_t numThreads) : _stopped(false)
    {
        for (size_t i = 0; i < numThreads; ++i)
        {
            _threads.emplace_back([this]
            {
                while (true)
                {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lock(_mutex);
                        _condition.wait(lock, [this] { return _stopped || !_tasks.empty(); });
                        if (_stopped && _tasks.empty()) return;
                        task = std::move(_tasks.front()); _tasks.pop();
                    }
                    task();
                }
            });
        }
    }

    ~ThreadPool()
    {
        { std::unique_lock<std::mutex> lock(_mutex); _stopped = true; } _condition.notify_all();
        for (size_t i = 0; i < _threads.size(); ++i) { _threads[i].join(); }
    }

    template <class F, class... Args> void enqueue(F&& func, Args &&... args)
    {
        { std::unique_lock<std::mutex> lock(_mutex); _tasks.emplace(std::bind(func, args...)); }
        _condition.notify_one();
    }

private:
    std::vector<std::thread> _threads;
    std::queue<std::function<void()>> _tasks;
    std::condition_variable _condition;
    std::mutex _mutex; bool _stopped;
};

/* Replace every geometry of the scene with its Draco-compressed version */
class GeomCompressor : public osg::NodeVisitor
{
public:
    virtual void apply(osg::PagedLOD& node)
    {
        node.setDatabasePath(""); traverse(node);
    }

    virtual void apply(osg::Geode& geode)
    {
        for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
        {
            osg::Geometry* geom = geode.getDrawable(i)->asGeometry();
            if (!geom) continue;

            osg::ref_ptr<osgVerse::DracoGeometry> geom2 = new osgVerse::DracoGeometry(*geom);
            geode.replaceDrawable(geom, geom2.get());
        }
        traverse(geode);
    }
};

/* Re-save one tile file: Draco geometry + optimized/inline textures */
static void processFile(const std::string& prefix, const std::string& dirName,
                        const std::string& dbBase, const std::string& fileName, bool savingToDB)
{
    std::string tileName = prefix + dirName + "/" + fileName;
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(tileName);
    if (!node.valid()) return;

    std::string dbFileName = dbBase + dirName + "/" + fileName;
    if (!savingToDB) osgDB::makeDirectoryForFile(dbFileName);

    GeomCompressor rdp;
    rdp.setTraversalMode(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN);
    node->accept(rdp);

    osgVerse::TextureOptimizer opt(true, "optimize_tex_" + nanoid::generate(8));
    opt.setGeneratingMipmaps(true); opt.setAutoResizingTextures(true); node->accept(opt);

    osg::ref_ptr<osgDB::Options> options = new osgDB::Options("WriteImageHint=IncludeFile");
    options->setPluginStringData("UseBASISU", "1");
    osgDB::writeNodeFile(*node, dbFileName, options.get());
    opt.deleteSavedTextures();
    std::cout << "Re-saving " << fileName << "\n";
}

/* Install the osgVerse pseudo-loaders and the global read callback (gaussian sorter,
   fixed-function removal, ...) without changing the current working directory. */
static void initRuntime(int argc, char** argv)
{
    // Same UTF-8 locale setup as osgVerse::globalInitialize(): without it the
    // CRT treats UTF-8 paths as ANSI, so BIM readers cannot open non-ASCII
    // file names (e.g. Chinese dataset folders). Unlike globalInitialize this
    // does not touch the current working directory.
    std::setlocale(LC_ALL, ".UTF8");
    osgDB::Registry* registry = osgDB::Registry::instance();
    const char* splatExtensions[] = { "ply", "splat", "spz", "ksplat", "sog", "lcc", "lcc2" };
    for (size_t i = 0; i < sizeof(splatExtensions) / sizeof(splatExtensions[0]); ++i)
        registry->addFileExtensionAlias(splatExtensions[i], "verse_3dgs");
    const char* meshExtensions[] = { "gltf", "glb", "vrm", "fbx", "stl" };
    const char* meshLoaders[] = { "verse_gltf", "verse_gltf", "verse_gltf", "verse_fbx", "verse_mesh" };
    for (size_t i = 0; i < sizeof(meshExtensions) / sizeof(meshExtensions[0]); ++i)
        registry->addFileExtensionAlias(meshExtensions[i], meshLoaders[i]);
    const char* bimExtensions[] = { "rvt", "rfa", "ifc", "ifczip", "nwc", "nwd", "nwf",
                                    "dwg", "dxf", "dgn", "svf", "db1", "db2", "dg",
                                    "pla", "pln", "bimx", "frag", "skp" };
    for (size_t i = 0; i < sizeof(bimExtensions) / sizeof(bimExtensions[0]); ++i)
        registry->addFileExtensionAlias(bimExtensions[i], "verse_bim");
    // Make database protocols available for plain mongodb://.../file.osgb reads.
    // Preload the KTX plugin as well so a stale osgdb_ktx in the plugin folder
    // cannot be selected first for plain .ktx texture files.
    registry->loadLibrary(registry->createLibraryNameForExtension("verse_mongodb"));
    registry->loadLibrary(registry->createLibraryNameForExtension("verse_ktx"));
    registry->setReadFileCallback(new osgVerse::GlobalReadFileCallback(
        osgVerse::defaultInitParameters()));

    if (!osgDB::fileExists(SHADER_DIR + "gaussian_splatting.vert.glsl") &&
        argv && argv[0])
    {
        std::string exeDir = osgDB::getFilePath(osgDB::getRealPath(argv[0]));
        std::string baseDir = osgDB::getRealPath(exeDir + "/..");
        if (!baseDir.empty() &&
            osgDB::fileExists(baseDir + "/shaders/gaussian_splatting.vert.glsl"))
        {
            BASE_DIR = baseDir;
            SHADER_DIR = baseDir + "/shaders/";
        }
    }
}

static std::vector<std::string> gatherPositional(osg::ArgumentParser& arguments, int startIndex = 2)
{
    std::vector<std::string> result;
    for (int i = startIndex; i < arguments.argc(); ++i)
    {
        std::string value(arguments.argv()[i]);
        if (value.empty() || value[0] == '-') continue;
        // A non-option token directly following an option belongs to that option
        // (some options taking values are consumed later than this call)
        if (i > startIndex)
        {
            std::string prev(arguments.argv()[i - 1]);
            if (!prev.empty() && prev[0] == '-') continue;
        }
        result.push_back(value);
    }
    return result;
}

static int viewScene(osg::Node* scene, float lodScale, const std::string& animPath)
{
    osgViewer::Viewer viewer;
    viewer.getCamera()->setLODScale(lodScale);
    viewer.getDatabasePager()->setDrawablePolicy(osgDB::DatabasePager::USE_VERTEX_BUFFER_OBJECTS);
    viewer.getDatabasePager()->setUnrefImageDataAfterApplyPolicy(true, true);
    viewer.getDatabasePager()->setTargetMaximumNumberOfPageLOD(1000);

    // Gaussian splats are sorted per frame by the sorter installed by the read callback
    osgVerse::GlobalReadFileCallback* callback = osgVerse::getGlobalFileCallback();
    if (callback && callback->getGaussian())
    {
        osgVerse::GaussianSorter* sorter = dynamic_cast<osgVerse::GaussianSorter*>(
            callback->getGaussian()->sorterBase.get());
        if (sorter) viewer.getCamera()->setPreDrawCallback(new osgVerse::GaussianSortCallback(sorter));
    }

    if (!animPath.empty())
    {
        osgGA::AnimationPathManipulator* apm = new osgGA::AnimationPathManipulator(animPath);
        if (!apm->getAnimationPath()->empty()) viewer.setCameraManipulator(apm);
        else viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    }
    else
        viewer.setCameraManipulator(new osgGA::TrackballManipulator);

    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    viewer.addEventHandler(new osgGA::StateSetManipulator(viewer.getCamera()->getStateSet()));
    viewer.setSceneData(scene);
    viewer.setUpViewOnSingleScreen(0);
    viewer.run();
    return 0;
}

/* ---------------------------- mesh verification --------------------------- */

struct VertexKey
{
    unsigned int bits[3];
    bool operator<(const VertexKey& rhs) const
    {
        for (int i = 0; i < 3; ++i) { if (bits[i] != rhs.bits[i]) return bits[i] < rhs.bits[i]; }
        return false;
    }
};

static VertexKey makeVertexKey(const osg::Vec3& v)
{
    VertexKey k;
    for (int i = 0; i < 3; ++i)
    {
        float f = v[i]; unsigned int u = 0;
        if (f != 0.f) memcpy(&u, &f, 4);
        k.bits[i] = u;
    }
    return k;
}

class VertexKeyCollector : public osg::NodeVisitor
{
public:
    VertexKeyCollector(std::set<VertexKey>& keys) : _keys(keys)
    { setTraversalMode(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN); }

    void apply(osg::Geometry& geom)
    {
        osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom.getVertexArray());
        if (va) { for (size_t i = 0; i < va->size(); ++i) _keys.insert(makeVertexKey((*va)[i])); }
    }
protected:
    std::set<VertexKey>& _keys;
};

class PlodRefCollector : public osg::NodeVisitor
{
public:
    PlodRefCollector(std::vector<std::string>& refs) : _refs(refs)
    { setTraversalMode(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN); }

    void apply(osg::PagedLOD& plod)
    {
        for (unsigned int i = 0; i < plod.getNumFileNames(); ++i)
        { std::string f = plod.getFileName(i); if (!f.empty()) _refs.push_back(f); }
        traverse(plod);
    }
protected:
    std::vector<std::string>& _refs;
};

class TileMetadataCollector : public osg::NodeVisitor
{
public:
    TileMetadataCollector() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                              numGeometries(0), numWithMetadata(0), numNamed(0),
                              numProperties(0) {}

    void apply(osg::Geometry& geom)
    {
        numGeometries++;
        std::string text;
        if (geom.getUserValue("MetadataJSON", text) && !text.empty()) numWithMetadata++;
        if (!geom.getName().empty()) numNamed++;
        osg::UserDataContainer* udc = geom.getUserDataContainer();
        if (udc) for (unsigned int i = 0; i < udc->getNumUserObjects(); ++i)
        {
            osg::Object* object = udc->getUserObject(i);
            if (object && object->getName().find('.') != std::string::npos)
                numProperties++;  // flattened "Pset.Property" user value
        }
    }

    int numGeometries, numWithMetadata, numNamed, numProperties;
};

static int verifyTiles(const std::string& dir, const std::string& rootName, bool checkBorders)
{
    std::vector<std::string> queue;
    std::set<std::string> visited;
    std::map<std::string, std::set<VertexKey>> vertices;
    queue.push_back(rootName);
    int numRefs = 0, numMissing = 0;
    int numGeometries = 0, numWithMetadata = 0, numNamed = 0, printedMeta = 0;
    while (!queue.empty())
    {
        std::string name = queue.back(); queue.pop_back();
        if (!visited.insert(name).second) continue;
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(osgDB::concatPaths(dir, name));
        if (!node.valid())
        { std::cout << "[Verify] Cannot load " << name << "\n"; numMissing++; continue; }

        std::set<VertexKey> keys;
        VertexKeyCollector vkc(keys); node->accept(vkc);
        vertices[name] = keys;
        TileMetadataCollector tmc; node->accept(tmc);
        numGeometries += tmc.numGeometries;
        numWithMetadata += tmc.numWithMetadata;
        numNamed += tmc.numNamed;
        if (tmc.numWithMetadata > 0 && printedMeta++ < 5)
            std::cout << "  [meta] " << name << ": " << tmc.numWithMetadata << "/"
                      << tmc.numGeometries << " geometries carry MetadataJSON\n";
        std::vector<std::string> refs;
        PlodRefCollector prc(refs); node->accept(prc);
        numRefs += (int)refs.size();
        // Child file names are relative to the directory of the referencing tile,
        // so a top-grid root can keep its whole pyramid inside its own subdirectory.
        const std::string childDir = osgDB::getFilePath(name);
        for (size_t r = 0; r < refs.size(); ++r)
        {
            std::string child = childDir.empty() ? refs[r]
                                                 : osgDB::concatPaths(childDir, refs[r]);
            std::replace(child.begin(), child.end(), '\\', '/');
            queue.push_back(child);
        }
    }

    // Group files of one tile (base + its _LOD0.._LODk chain)
    std::map<std::string, std::vector<std::string>> groups;
    for (std::map<std::string, std::set<VertexKey>>::const_iterator itr = vertices.begin();
        itr != vertices.end(); ++itr)
    {
        std::string base = itr->first.substr(0, itr->first.size() - 5);  // strip .osgb
        std::string::size_type pos = base.rfind("_LOD");
        if (pos != std::string::npos)
        {
            bool digits = true;
            for (size_t i = pos + 4; i < base.size(); ++i)
                if (!isdigit((unsigned char)base[i])) { digits = false; break; }
            if (digits && pos + 4 < base.size()) base = base.substr(0, pos);
        }
        groups[base].push_back(itr->first);
    }

    // Finest level of each leaf tile group (>=2 files = a real LOD chain)
    std::vector<std::string> leafBases;
    std::map<std::string, std::string> finestFile;
    for (std::map<std::string, std::vector<std::string>>::const_iterator
        itr = groups.begin(); itr != groups.end(); ++itr)
    {
        if (itr->second.size() < 2) continue;
        std::string finest = itr->first + ".osgb";
        for (size_t i = 0; i < itr->second.size(); ++i)
            if (itr->second[i] == itr->first + "_LOD0.osgb") finest = itr->second[i];
        finestFile[itr->first] = finest;
        leafBases.push_back(itr->first);
    }

    // Vertices shared by >=2 leaf tiles are (by construction) cut-plane vertices
    std::map<VertexKey, std::set<std::string>> shared;
    for (size_t i = 0; i < leafBases.size(); ++i)
    {
        const std::set<VertexKey>& vs = vertices[finestFile[leafBases[i]]];
        for (std::set<VertexKey>::const_iterator itr = vs.begin(); itr != vs.end(); ++itr)
            shared[*itr].insert(leafBases[i]);
    }
    size_t numShared = 0;
    for (std::map<VertexKey, std::set<std::string>>::iterator itr = shared.begin();
        itr != shared.end();)
    {
        if (itr->second.size() < 2) { shared.erase(itr++); }
        else { numShared++; ++itr; }
    }

    // Every LOD file of a tile must keep all of its shared border vertices
    size_t checked = 0, missingBorder = 0;
    int printed = 0;
    if (!checkBorders)
        std::cout << "[Verify] Border-vertex check disabled (object snapping can make "
                     "vertex positions coincide across tiles)\n";
    else
    for (std::map<VertexKey, std::set<std::string>>::const_iterator itr = shared.begin();
        itr != shared.end(); ++itr)
    {
        for (std::set<std::string>::const_iterator b = itr->second.begin();
            b != itr->second.end(); ++b)
        {
            const std::vector<std::string>& files = groups[*b];
            for (size_t f = 0; f < files.size(); ++f)
            {
                checked++;
                if (vertices[files[f]].find(itr->first) == vertices[files[f]].end())
                {
                    missingBorder++;
                    if (printed++ < 40)
                    {
                        float v[3];
                        for (int i = 0; i < 3; ++i) memcpy(&v[i], &itr->first.bits[i], 4);
                        std::cout << "  [lost] " << files[f] << " : "
                                  << v[0] << " " << v[1] << " " << v[2] << "\n";
                    }
                }
            }
        }
    }

    std::cout << "[Verify] files=" << vertices.size()
              << ", plod refs=" << numRefs << ", unreadable=" << numMissing
              << ", leaf tiles=" << leafBases.size()
              << ", shared border vertices=" << numShared
              << ", LOD border checks=" << checked
              << ", lost=" << missingBorder << "\n";
    std::cout << "[Verify] geometries=" << numGeometries << ", with MetadataJSON="
              << numWithMetadata << ", named=" << numNamed << "\n";
    bool noSplit = (leafBases.size() <= 1);  // no spatial split: no borders to check
    if (noSplit) std::cout << "[Verify] No spatial split, checking file references only\n";
    if (numRefs == 0) std::cout << "[Verify] Single tile, no PagedLOD references to follow\n";
    bool ok = (numMissing == 0 &&
               (!checkBorders || (missingBorder == 0 && (numRefs == 0 || noSplit || numShared > 0))));
    std::cout << "[Verify] " << (ok ? "PASSED" : "FAILED") << "\n";
    return ok ? 0 : 1;
}

/* -------------------------- gaussian verification ------------------------- */

class SplatCountCollector : public osg::NodeVisitor
{
public:
    SplatCountCollector() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                            numSplats(0) {}

    void apply(osg::Geometry& geom)
    {
        osgVerse::GaussianGeometry* gauss = dynamic_cast<osgVerse::GaussianGeometry*>(&geom);
        if (gauss) numSplats += gauss->getNumSplats();
    }

    size_t numSplats;
};

/* Split "<base>_LOD<index>.<ext>" into (base, index); index is -1 for a base tile file */
static std::string gaussianChainBase(const std::string& name, int& index)
{
    std::string base = name;
    std::string::size_type dot = base.rfind('.');
    if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);

    index = -1;
    std::string::size_type pos = base.rfind("_LOD");
    if (pos == std::string::npos || pos + 4 >= base.size()) return base;

    bool digits = true;
    for (size_t i = pos + 4; i < base.size(); ++i)
        if (!isdigit((unsigned char)base[i])) { digits = false; break; }
    if (!digits) return base;
    index = atoi(base.c_str() + pos + 4);
    return base.substr(0, pos);
}

/* Locate the schedulable root file of a gaussian tile set, whose payload may use any
   gaussian extension (the PagedLOD graph itself is always osgb) */
static std::string findGaussianRootFile(const std::string& dir, const std::string& base)
{
    std::string defaultName = base + ".osgb";
    if (osgDB::fileExists(osgDB::concatPaths(dir, defaultName))) return defaultName;

    osgDB::DirectoryContents files = osgDB::getDirectoryContents(dir);
    for (size_t i = 0; i < files.size(); ++i)
    {
        std::string name = osgDB::getSimpleFileName(files[i]);
        if (osgDB::getNameLessExtension(name) == base) return name;
    }
    return defaultName;
}

static int verifyGaussianTiles(const std::string& dir, const std::string& rootName)
{
    std::vector<std::string> queue;
    std::set<std::string> visited;
    std::map<std::string, size_t> splatCounts;
    queue.push_back(rootName);

    int numRefs = 0, numMissing = 0, numEmpty = 0;
    while (!queue.empty())
    {
        std::string name = queue.back(); queue.pop_back();
        if (!visited.insert(name).second) continue;
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(osgDB::concatPaths(dir, name));
        if (!node.valid())
        { std::cout << "[VerifyGaussian] Cannot load " << name << "\n"; numMissing++; continue; }

        SplatCountCollector scc; node->accept(scc);
        std::vector<std::string> refs;
        PlodRefCollector prc(refs); node->accept(prc);
        if (scc.numSplats == 0 && refs.empty()) numEmpty++;  // index files may be empty

        splatCounts[name] = scc.numSplats;
        numRefs += (int)refs.size();
        queue.insert(queue.end(), refs.begin(), refs.end());
    }

    // Per tile: the LOD chain must go from fine to coarse with a decreasing splat count
    std::map<std::string, std::map<int, size_t>> chains;
    for (std::map<std::string, size_t>::const_iterator itr = splatCounts.begin();
        itr != splatCounts.end(); ++itr)
    {
        int index = -1;
        std::string base = gaussianChainBase(itr->first, index);
        chains[base][index] = itr->second;
    }

    int numChains = 0, numViolations = 0, printed = 0;
    for (std::map<std::string, std::map<int, size_t>>::const_iterator itr = chains.begin();
        itr != chains.end(); ++itr)
    {
        if (itr->second.size() < 2) continue;
        numChains++;

        // Display order is coarse to fine: base file (coarsest inline level), then
        // _LOD<max> .. _LOD0 where _LOD0 is the finest level. Counts must not shrink
        // while moving towards the finer end.
        int maxIndex = -1;
        for (std::map<int, size_t>::const_iterator c = itr->second.begin();
            c != itr->second.end(); ++c)
            maxIndex = (c->first > maxIndex) ? c->first : maxIndex;

        size_t previous = 0; bool havePrevious = false;
        std::map<int, size_t>::const_iterator base = itr->second.find(-1);
        if (base != itr->second.end()) { previous = base->second; havePrevious = true; }
        for (int i = maxIndex; i >= 0; --i)
        {
            std::map<int, size_t>::const_iterator c = itr->second.find(i);
            if (c == itr->second.end()) continue;
            size_t count = c->second;
            if (havePrevious && count < previous)
            {
                numViolations++;
                if (printed++ < 8)
                    std::cout << "  [count] " << itr->first << " LOD" << i
                              << " has fewer splats than the coarser level\n";
            }
            previous = count; havePrevious = true;
        }
    }

    size_t rootSplats = splatCounts.count(rootName) ? splatCounts[rootName] : 0;
    std::cout << "[VerifyGaussian] files=" << splatCounts.size()
              << ", plod refs=" << numRefs << ", unreadable=" << numMissing
              << ", empty files=" << numEmpty << ", LOD chains=" << numChains
              << ", non-monotonic=" << numViolations
              << ", root inline splats=" << rootSplats << "\n";
    if (numRefs == 0) std::cout << "[VerifyGaussian] Single tile, no PagedLOD references\n";
    bool ok = (numMissing == 0 && numEmpty == 0 && numViolations == 0);
    std::cout << "[VerifyGaussian] " << (ok ? "PASSED" : "FAILED") << "\n";
    return ok ? 0 : 1;
}

/* ------------------------------- b3dm checks ------------------------------ */

struct B3dmHeaderInfo
{
    bool ok;
    unsigned int length, featureJsonSize, batchJsonSize;
    int batchLength, userDataEntries, entriesWithGuid;
    std::string magic, featureTable, batchTable;
    std::vector<std::string> entrySummaries;
    B3dmHeaderInfo() : ok(false), length(0), featureJsonSize(0), batchJsonSize(0),
                       batchLength(0), userDataEntries(0), entriesWithGuid(0) {}
};

static B3dmHeaderInfo readB3dmHeader(const std::string& file)
{
    B3dmHeaderInfo info;
    std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
    if (!in) return info;

    char header[28] = { 0 };
    if (!in.read(header, 28)) return info;
    info.magic.assign(header, 4);
    if (info.magic != "b3dm") return info;
    unsigned int featureBin = 0, batchBin = 0;
    memcpy(&info.length, header + 8, 4);
    memcpy(&info.featureJsonSize, header + 12, 4);
    memcpy(&featureBin, header + 16, 4);
    memcpy(&info.batchJsonSize, header + 20, 4);
    memcpy(&batchBin, header + 24, 4);

    if (info.featureJsonSize > 0)
    {
        info.featureTable.resize(info.featureJsonSize);
        if (!in.read(&info.featureTable[0], info.featureJsonSize)) return info;
    }
    if (featureBin > 0) in.seekg(featureBin, std::ios::cur);
    if (info.batchJsonSize > 0)
    {
        info.batchTable.resize(info.batchJsonSize);
        if (!in.read(&info.batchTable[0], info.batchJsonSize)) return info;
    }
    info.ok = true;

    picojson::value table;
    if (!info.featureTable.empty() && picojson::parse(table, info.featureTable).empty() &&
        table.is<picojson::object>() && table.contains("BATCH_LENGTH"))
    {
        picojson::value& value = table.get("BATCH_LENGTH");
        if (value.is<double>()) info.batchLength = (int)value.get<double>();
    }
    if (info.batchTable.empty() || !picojson::parse(table, info.batchTable).empty() ||
        !table.is<picojson::object>()) return info;

    picojson::object& batch = table.get<picojson::object>();
    picojson::array* entries = NULL;
    picojson::object::iterator userData = batch.find("user_data");
    if (userData != batch.end() && userData->second.is<picojson::array>())
        entries = &userData->second.get<picojson::array>();
    else
    {
        for (picojson::object::iterator itr = batch.begin(); itr != batch.end(); ++itr)
            if (itr->second.is<picojson::array>())
            { entries = &itr->second.get<picojson::array>(); break; }
    }
    if (!entries) return info;

    info.userDataEntries = (int)entries->size();
    for (size_t i = 0; i < entries->size(); ++i)
    {
        picojson::value& entry = (*entries)[i];
        if (!entry.is<picojson::object>()) continue;
        picojson::object& object = entry.get<picojson::object>();
        std::string summary;
        if (object.count("guid") && object["guid"].is<std::string>()) info.entriesWithGuid++;
        if (info.entrySummaries.size() < 3)
        {
            const char* keys[] = { "guid", "name", "category", "level", "typeName" };
            for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); ++k)
            {
                picojson::object::iterator itr = object.find(keys[k]);
                if (itr == object.end() || !itr->second.is<std::string>()) continue;
                if (!summary.empty()) summary += ", ";
                summary += std::string(keys[k]) + "=" + itr->second.get<std::string>();
            }
            info.entrySummaries.push_back(summary.empty() ? std::string("(no identity fields)")
                                                          : summary);
        }
    }
    return info;
}

static int runB3dmInfo(osg::ArgumentParser& arguments)
{
    bool readBack = arguments.read("--read");
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.empty())
    {
        std::cout << "Usage: " << arguments.getApplicationName()
                  << " b3dm-info <file.b3dm...> [--read]\n";
        return 1;
    }

    int failed = 0;
    for (size_t i = 0; i < pos.size(); ++i)
    {
        B3dmHeaderInfo info = readB3dmHeader(pos[i]);
        if (!info.ok)
        { std::cout << "[b3dm] Cannot read b3dm header: " << pos[i] << "\n"; failed++; continue; }

        std::cout << "[b3dm] " << osgDB::getSimpleFileName(pos[i])
                  << ": length=" << info.length << ", ftJson=" << info.featureJsonSize
                  << ", btJson=" << info.batchJsonSize << ", BATCH_LENGTH=" << info.batchLength
                  << ", user_data=" << info.userDataEntries
                  << ", with guid=" << info.entriesWithGuid << "\n";
        for (size_t e = 0; e < info.entrySummaries.size(); ++e)
            std::cout << "    [" << e << "] " << info.entrySummaries[e] << "\n";

        if (readBack)
        {   // prove the runtime path: b3dm -> GLB -> OSG with batch metadata attached
            osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(pos[i] + ".verse_tiles");
            if (!node.valid())
            { std::cout << "    read-back: FAILED to load\n"; failed++; continue; }
            TileMetadataCollector tmc; node->accept(tmc);
            std::cout << "    read-back: " << tmc.numWithMetadata << "/" << tmc.numGeometries
                      << " geometries with MetadataJSON, " << tmc.numProperties
                      << " flattened property values\n";
        }
    }
    return failed == 0 ? 0 : 1;
}

static void collectTilesetUris(const picojson::value& tile, std::vector<std::string>& uris)
{
    if (!tile.is<picojson::object>()) return;
    picojson::object& object = const_cast<picojson::value&>(tile).get<picojson::object>();
    picojson::object::iterator content = object.find("content");
    if (content != object.end() && content->second.is<picojson::object>())
    {
        picojson::object& c = content->second.get<picojson::object>();
        const char* keys[] = { "uri", "url" };
        for (size_t i = 0; i < 2; ++i)
        {
            picojson::object::iterator itr = c.find(keys[i]);
            if (itr != c.end() && itr->second.is<std::string>())
            { uris.push_back(itr->second.get<std::string>()); break; }
        }
    }
    picojson::object::iterator children = object.find("children");
    if (children != object.end() && children->second.is<picojson::array>())
    {
        picojson::array& array = children->second.get<picojson::array>();
        for (size_t i = 0; i < array.size(); ++i) collectTilesetUris(array[i], uris);
    }
}

/* Walk a tileset.json and check every b3dm content: BATCH_LENGTH > 0 and one
   user_data entry per batch. This is the headless "did the properties survive"
   gate for the 3D Tiles output. */
static int runVerify3dtiles(osg::ArgumentParser& arguments)
{
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.empty())
    {
        std::cout << "Usage: " << arguments.getApplicationName()
                  << " verify-3dtiles <tileset.json | tile_dir>\n";
        return 1;
    }

    std::string tilesetFile = pos[0];
    if (osgDB::getLowerCaseFileExtension(tilesetFile) != "json")
        tilesetFile = osgDB::concatPaths(tilesetFile, "tileset.json");
    std::ifstream in(tilesetFile.c_str());
    if (!in) { std::cout << "[Verify3dtiles] Cannot open " << tilesetFile << "\n"; return 1; }

    picojson::value document; std::string error = picojson::parse(document, in);
    if (!error.empty() || !document.is<picojson::object>() || !document.contains("root"))
    {
        std::cout << "[Verify3dtiles] Invalid tileset: " << error << "\n"; return 1;
    }

    std::vector<std::string> uris;
    collectTilesetUris(document.get("root"), uris);
    std::string baseDir = osgDB::getFilePath(tilesetFile);
    int b3dmCount = 0, okTiles = 0, badTiles = 0, entries = 0, withGuid = 0, printed = 0;
    for (size_t i = 0; i < uris.size(); ++i)
    {
        const std::string& uri = uris[i];
        if (osgDB::getLowerCaseFileExtension(uri) == "json") continue;  // nested tileset
        std::string path = osgDB::isAbsolutePath(uri) ? uri : osgDB::concatPaths(baseDir, uri);
        B3dmHeaderInfo info = readB3dmHeader(path);
        b3dmCount++;
        if (!info.ok)
        { badTiles++; std::cout << "  [bad] " << uri << ": unreadable b3dm\n"; continue; }

        bool good = (info.batchLength > 0 && info.userDataEntries == info.batchLength);
        if (good) okTiles++; else
        {
            badTiles++;
            std::cout << "  [bad] " << uri << ": BATCH_LENGTH=" << info.batchLength
                      << ", user_data=" << info.userDataEntries << "\n";
        }
        entries += info.userDataEntries; withGuid += info.entriesWithGuid;
        if (printed++ < 5)
        {
            std::cout << "  [tile] " << uri << ": BATCH_LENGTH=" << info.batchLength
                      << ", user_data=" << info.userDataEntries
                      << ", with guid=" << info.entriesWithGuid;
            if (!info.entrySummaries.empty()) std::cout << " (" << info.entrySummaries[0] << ")";
            std::cout << "\n";
        }
    }

    std::cout << "[Verify3dtiles] b3dm contents=" << b3dmCount << ", ok=" << okTiles
              << ", bad=" << badTiles << ", user_data entries=" << entries
              << ", with guid=" << withGuid << "\n";
    bool ok = (b3dmCount > 0 && badTiles == 0);
    std::cout << "[Verify3dtiles] " << (ok ? "PASSED" : "FAILED") << "\n";
    return ok ? 0 : 1;
}

/* ----------------------------- command helpers ---------------------------- */

static void printShortUsage(osg::ArgumentParser& arguments, const std::string& command)
{
    std::string app = arguments.getApplicationName();
    if (command == "create")
        std::cout << "Usage: " << app << " create <input_model> <output_dir> [--tri-per-tile N]\n"
                  << "       ...    Add --help for all options.\n";
    else if (command == "gaussian")
        std::cout << "Usage: " << app << " gaussian <input_splats> <output_dir> [--splats-per-tile N]\n"
                  << "       ...    Add --help for all options.\n";
    else if (command == "vector")
        std::cout << "Usage: " << app << " vector <input_features> <output_dir> [--feats-per-tile N]\n"
                  << "       ...    Add --help for all options.\n";
    else
        std::cout << "Usage: " << app << " " << command << " ...  Add --help for all options.\n";
}

/* Export an existing tile pyramid to a Cesium 3D Tiles tileset (--3dtiles <dir>). */
/* Parse top-level grid options shared by the create / vector / gaussian commands */
static bool readTopGridOptions(osg::ArgumentParser& arguments, osgVerse::TileTopGridOptions& opt)
{
    std::string mode;
    if (!arguments.read("--top-grid", mode)) return true;
    if (mode == "single") opt.mode = osgVerse::TileTopGridOptions::SINGLE;
    else if (mode == "auto") opt.mode = osgVerse::TileTopGridOptions::AUTO_COUNT;
    else if (mode == "geo") opt.mode = osgVerse::TileTopGridOptions::GEOGRAPHIC;
    else if (mode == "manual") opt.mode = osgVerse::TileTopGridOptions::MANUAL;
    else { std::cout << "[Error] Unknown --top-grid mode: " << mode << "\n"; return false; }

    int tmp = 0, gx = 0, gy = 0;
    double tmpd = 0.0, lonCell = 0.0, latCell = 0.0;
    if (arguments.read("--top-per-root", tmp) && tmp > 0) opt.maxItemsPerRoot = (size_t)tmp;
    if (arguments.read("--top-grid-manual", gx, gy) && gx > 0 && gy > 0)
    { opt.gridX = gx; opt.gridY = gy; }
    if (arguments.read("--geo-cell", lonCell, latCell) && lonCell > 0.0 && latCell > 0.0)
    { opt.lonCellDeg = lonCell; opt.latCellDeg = latCell; }
    return true;
}

static bool exportTo3dtiles(osg::ArgumentParser& arguments,
                            const std::vector<std::string>& rootTileFiles,
                            const std::string& outDir, bool defaultOsgbContent,
                            bool hasOrigin = false, double lon = 0.0, double lat = 0.0, double h = 0.0);

static bool exportTo3dtiles(osg::ArgumentParser& arguments,
                            const std::vector<std::string>& rootTileFiles,
                            bool defaultOsgbContent)
{
    std::string outDir;
    if (!arguments.read("--3dtiles", outDir) || outDir.empty()) return true;  // not requested
    return exportTo3dtiles(arguments, rootTileFiles, outDir, defaultOsgbContent);
}

static bool exportTo3dtiles(osg::ArgumentParser& arguments,
                            const std::vector<std::string>& rootTileFiles,
                            const std::string& outDir, bool defaultOsgbContent,
                            bool hasOrigin, double lon, double lat, double h)
{
    if (outDir.empty()) return true;  // not requested

    osgVerse::SaveScene3dtiles::Parameters p3;
    if (arguments.read("--merge-batches")) p3.mergeBatches = true;
    if (arguments.read("--generate-normals")) p3.generateNormals = true;
    float geScale = p3.geometricErrorScale;
    if (arguments.read("--geometric-error-scale", geScale) && geScale > 0.0f)
        p3.geometricErrorScale = geScale;
    if (defaultOsgbContent || arguments.read("--3dtiles-osgb"))
        p3.format = osgVerse::SaveScene3dtiles::OSGB_CONTENT;  // payload not expressible as b3dm
    if (arguments.read("--batch-table")) p3.writeBatchTable = true;
    std::string tableName;
    if (arguments.read("--batch-table-name", tableName) && !tableName.empty())
        p3.batchTableName = tableName;
    if (!hasOrigin) hasOrigin = arguments.read("--origin", lon, lat, h);
    if (hasOrigin)
    { p3.hasOrigin = true; p3.lonDeg = lon; p3.latDeg = lat; p3.heightM = h; }

    osg::ref_ptr<osgVerse::SaveScene3dtiles> saver = new osgVerse::SaveScene3dtiles;
    saver->setParameters(p3);
    std::cout << "Exporting 3D Tiles (" << rootTileFiles.size() << " root tiles) => "
              << outDir << "...\n";
    if (!saver->run(rootTileFiles, outDir))
    { std::cout << "[Error] 3D Tiles export failed\n"; return false; }
    std::cout << saver->getNumTiles() << " tiles exported, tileset: "
              << saver->getTilesetFileName() << "\n";
    return true;
}

/* -------------------------------- commands -------------------------------- */

static int runCreate(osg::ArgumentParser& arguments)
{
    osgVerse::OsgbTileCreator::Parameters params;
    int tmp = 0; float tmpf = 0.0f;
    if (arguments.read("--tri-per-tile", tmp)) params.maxTrianglesPerTile = tmp;
    if (arguments.read("--min-tris", tmp)) params.minTrianglesToSplit = tmp;
    if (arguments.read("--max-level", tmp)) params.maxSplitLevels = tmp;
    if (arguments.read("--lod-levels", tmp)) params.maxLodLevels = tmp;
    if (arguments.read("--min-lod-tris", tmp)) params.minTrianglesPerLod = tmp;
    if (arguments.read("--lod-ratio", tmpf)) params.lodSimplifyRatio = tmpf;
    if (arguments.read("--lod-max-error", tmpf)) params.lodSimplifyMaxError = tmpf;
    if (arguments.read("--lod-keep-all")) params.lodDropSmallObjects = false;
    if (arguments.read("--no-simplify-extent", tmpf) && tmpf >= 0.0f)
        params.simplifyMaxExtent = tmpf;  // 0 disables the large-sheet simplification skip
    if (arguments.read("--pixel", tmpf)) params.pixelSizeThreshold = tmpf;
    if (arguments.read("--no-weld")) params.weldVertices = false;
    if (arguments.read("--draco")) params.withDraco = true;
    if (arguments.read("--octree")) params.useOctree = true;
    if (arguments.read("--object-properties")) params.keepObjectMetadata = true;
    if (arguments.read("--object-snap-tris", tmp) && tmp > 0) params.maxObjectTrianglesToCut = tmp;
    if (arguments.read("--object-snap-size", tmpf) && tmpf > 0.0f) params.maxObjectExtentToCut = tmpf;
    if (arguments.read("--no-auto-snap")) params.autoSnapObjects = false;
    if (arguments.read("--max-roots", tmp) && tmp > 0) params.maxRootTiles = tmp;
    if (arguments.read("--parent-tris", tmp)) params.parentTriangleBudget = tmp;
    bool bimMetadata = arguments.read("--bim-metadata");
    bool keepKtx = arguments.read("--keep-ktx-payload");
    if (arguments.read("--textures-external")) params.writeImagesExternal = true;
    if (arguments.read("--footprint-boost", tmpf)) params.footprintPriorityBoost = tmpf;
    if (arguments.read("--no-base-layer")) params.addBaseLayer = false;
    if (arguments.read("--base-budget", tmp) && tmp > 0) params.baseTriangleBudget = tmp;
    if (arguments.read("--no-tile-subdirs")) params.tileSubdirectories = false;
    if (!readTopGridOptions(arguments, params.topGrid)) return 1;
    bool noView = arguments.read("--no-view");

    // The 3D Tiles output directory is consumed first, so that it is never mistaken
    // for a positional argument of the multi-file input list below
    std::string tilesOutDir;
    arguments.read("--3dtiles", tilesOutDir);
    // Consume the 3-value --origin here too: gatherPositional() only skips the single token
    // after an option, so leaving latitude/height behind would add them as input files.
    double originLon = 0.0, originLat = 0.0, originH = 0.0;
    bool hasOrigin = arguments.read("--origin", originLon, originLat, originH);

    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2) { printShortUsage(arguments, "create"); return 1; }

    osg::ref_ptr<osgDB::Options> readOptions = new osgDB::Options;
    if (bimMetadata) readOptions->setPluginStringData("MetadataJson", "1");
    // Keep the original KTX2/BasisU payload of embedded textures: tiles then re-embed
    // it byte for byte instead of transcoding to DXT and blowing up the file size
    if (keepKtx) osgVerse::setReadingKtxFlag(osgVerse::ReadKtx_PassThrough, 1);
    // One or more source files: all but the last positional argument are inputs, which are
    // loaded into one group (each file keeps its own subtree and name, so the per-file
    // object identity survives the tiling). The last argument is the output directory.
    std::vector<std::string> inputFiles(pos.begin(), pos.end() - 1);
    osg::ref_ptr<osg::Group> multiRoot;
    if (inputFiles.size() > 1)
    {
        multiRoot = new osg::Group; multiRoot->setName("MultiFileRoot");
        for (size_t i = 0; i < inputFiles.size(); ++i)
        {
            osg::ref_ptr<osg::Node> child = osgDB::readNodeFile(inputFiles[i], readOptions.get());
            if (!child.valid()) { std::cout << "[Error] Cannot read " << inputFiles[i] << "\n"; return 1; }
            std::string base = osgDB::getSimpleFileName(inputFiles[i]);
            base = base.substr(0, base.find_last_of('.'));
            osg::ref_ptr<osg::MatrixTransform> holder = new osg::MatrixTransform;
            holder->setName(base); holder->addChild(child.get());
            // Keep the per-file identity: the name flows into each geometry's
            // MetadataJSON and ends up as the batch table entry of the 3D Tiles
            holder->setUserValue("MetadataJSON", "{\"name\":\"" + base + "\"}");
            multiRoot->addChild(holder.get());
        }
        std::cout << inputFiles.size() << " source files loaded\n";
    }

    osg::ref_ptr<osg::Node> node = multiRoot.valid() ? (osg::Node*)multiRoot.get()
                                                     : osgDB::readNodeFile(pos[0], readOptions.get());
    if (!node.valid()) { std::cout << "[Error] Cannot read " << pos[0] << "\n"; return 1; }

    osg::ref_ptr<osgVerse::OsgbTileCreator> creator = new osgVerse::OsgbTileCreator;
    creator->setParameters(params);
    std::cout << "Creating tiles of " << pos[0] << " => " << pos.back() << "...\n";
    if (!creator->run(node.get(), pos.back()))
    {
        std::cout << "[Error] Tile creation failed\n"; return 1;
    }
    std::cout << creator->getNumTiles() << " tile files created ("
              << creator->getNumTriangles() << " source triangles, "
              << creator->getRootTileFileNames().size() << " root tiles, "
              << creator->getNumSnappedObjects() << " objects kept whole)\n";
    if (keepKtx) osgVerse::setReadingKtxFlag(osgVerse::ReadKtx_PassThrough, 0);
    if (!exportTo3dtiles(arguments, creator->getRootTileFileNames(), tilesOutDir, false,
                         hasOrigin, originLon, originLat, originH))
        return 1;
    if (noView) return 0;

    osg::ref_ptr<osg::Node> tileRoot = osgDB::readNodeFile(creator->getRootTileFileName());
    if (!tileRoot.valid())
    {
        std::cout << "[Error] Cannot reload root tile: " << creator->getRootTileFileName() << "\n";
        return 1;
    }
    return viewScene(tileRoot.get(), 1.0f, "");
}

static int runGaussian(osg::ArgumentParser& arguments)
{
    osgVerse::GaussianTileCreator::Parameters params;
    int tmp = 0; float tmpf = 0.0f;
    if (arguments.read("--splats-per-tile", tmp)) params.maxSplatsPerTile = tmp;
    if (arguments.read("--min-splats", tmp)) params.minSplatsToSplit = tmp;
    if (arguments.read("--max-level", tmp)) params.maxSplitLevels = tmp;
    if (arguments.read("--lod-levels", tmp)) params.maxLodLevels = tmp;
    if (arguments.read("--min-lod-splats", tmp)) params.minSplatsPerLod = tmp;
    if (arguments.read("--lod-ratio", tmpf)) params.lodSimplifyRatio = tmpf;
    if (arguments.read("--merge-cap", tmpf)) params.mergeCapRatio = tmpf;
    if (arguments.read("--opacity-cut", tmpf)) params.opacityThreshold = tmpf;
    if (arguments.read("--k-neighbors", tmp)) params.kNeighbors = tmp;
    if (arguments.read("--pixel", tmpf)) params.pixelSizeThreshold = tmpf;
    if (arguments.read("--threads", tmp)) params.numThreads = tmp;
    if (arguments.read("--no-lod")) params.maxLodLevels = 1;
    if (arguments.read("--octree")) params.useOctree = true;
    if (arguments.read("--no-stream")) params.streamPly = false;
    params.writeLcc2Meta = arguments.read("--lcc2");
    std::string format; if (arguments.read("--format", format)) params.tileFormat = format;
    params.verbose = arguments.read("--verbose");
    if (!readTopGridOptions(arguments, params.topGrid)) return 1;
    bool noView = arguments.read("--no-view");

    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2) { printShortUsage(arguments, "gaussian"); return 1; }

    osg::ref_ptr<osgVerse::GaussianTileCreator> creator = new osgVerse::GaussianTileCreator;
    creator->setParameters(params);
    std::cout << "Creating gaussian tiles of " << pos[0] << " => " << pos[1] << "...\n";
    if (!creator->run(pos[0], pos[1]))
    {
        std::cout << "[Error] Gaussian tile creation failed\n"; return 1;
    }
    std::cout << creator->getNumTiles() << " tile files created ("
              << creator->getNumSplats() << " source splats, split depth "
              << creator->getNumSplitLevels() << ")\n";
    if (!creator->getLcc2MetaFileName().empty())
        std::cout << "LCC2 index: " << creator->getLcc2MetaFileName() << "\n";
    if (!exportTo3dtiles(arguments, creator->getRootTileFileNames(), true)) return 1;
    if (noView) return 0;

    std::string readFile = creator->getLcc2MetaFileName();
    if (readFile.empty()) readFile = creator->getRootTileFileName();
    osg::ref_ptr<osg::Node> tileRoot = osgDB::readNodeFile(readFile);
    if (!tileRoot.valid())
    {
        std::cout << "[Error] Cannot reload tile index: " << readFile << "\n";
        return 1;
    }
    return viewScene(tileRoot.get(), 1.0f, "");
}

static int runVector(osg::ArgumentParser& arguments)
{
    osgVerse::VectorTileCreator::Parameters params;
    int tmp = 0; float tmpf = 0.0f;
    if (arguments.read("--feats-per-tile", tmp)) params.maxFeaturesPerTile = tmp;
    if (arguments.read("--max-level", tmp)) params.maxSplitLevels = tmp;
    if (arguments.read("--pixel", tmpf)) params.pixelSizeThreshold = tmpf;
    if (arguments.read("--buffer", tmpf)) params.bufferRatio = tmpf;
    if (arguments.read("--with-features")) params.writeFeatureObjects = true;
    if (!readTopGridOptions(arguments, params.topGrid)) return 1;
    bool noView = arguments.read("--no-view");
    int maxFeatures = 0;
    arguments.read("--max-features", maxFeatures);

    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2) { printShortUsage(arguments, "vector"); return 1; }

    std::string input = pos[0];
    if (osgDB::getFileExtension(input) == "shp") input += ".verse_shp";
    osg::ref_ptr<osg::Object> obj = osgDB::readObjectFile(input);
    osg::ref_ptr<osgVerse::FeatureCollection> fc =
        dynamic_cast<osgVerse::FeatureCollection*>(obj.get());
    if (!fc.valid())
    { std::cout << "[Error] Cannot read feature collection from " << pos[0] << "\n"; return 1; }
    if (maxFeatures > 0 && (int)fc->features.size() > maxFeatures)
    {
        std::cout << "Sampling " << maxFeatures << " of " << fc->features.size()
                  << " features (--max-features)\n";
        fc->features.resize(maxFeatures);
    }
    std::cout << fc->features.size() << " features read from " << pos[0] << "\n";

    osg::ref_ptr<osgVerse::VectorTileCreator> creator = new osgVerse::VectorTileCreator;
    creator->setParameters(params);
    std::cout << "Creating vector tiles => " << pos[1] << "...\n";
    if (!creator->run(fc.get(), pos[1]))
    { std::cout << "[Error] Vector tile creation failed\n"; return 1; }
    std::cout << creator->getNumTiles() << " vector tile files created"
              << (creator->isGeographic() ? " (geographic degrees input)" : "") << "\n";
    if (creator->isGeographic())
    {
        const osg::Vec3d& o = creator->getOriginLLA();
        std::cout << "Origin LLA: " << o.x() << ", " << o.y() << ", " << o.z() << "\n";
    }
    if (!exportTo3dtiles(arguments, creator->getRootTileFileNames(), false)) return 1;
    if (noView) return 0;

    osg::ref_ptr<osg::Node> tileRoot = osgDB::readNodeFile(creator->getRootTileFileName());
    if (!tileRoot.valid())
    {
        std::cout << "[Error] Cannot reload root tile: " << creator->getRootTileFileName() << "\n";
        return 1;
    }
    return viewScene(tileRoot.get(), 1.0f, "");
}

static int runSave3dtiles(osg::ArgumentParser& arguments)
{
    bool noView = arguments.read("--no-view");
    osgVerse::SaveScene3dtiles::Parameters p3;
    if (arguments.read("--merge-batches")) p3.mergeBatches = true;
    if (arguments.read("--generate-normals")) p3.generateNormals = true;
    float geScale = p3.geometricErrorScale;
    if (arguments.read("--geometric-error-scale", geScale) && geScale > 0.0f)
        p3.geometricErrorScale = geScale;
    if (arguments.read("--3dtiles-osgb")) p3.format = osgVerse::SaveScene3dtiles::OSGB_CONTENT;
    if (arguments.read("--batch-table")) p3.writeBatchTable = true;
    std::string tableName;
    if (arguments.read("--batch-table-name", tableName) && !tableName.empty())
        p3.batchTableName = tableName;
    double lon = 0.0, lat = 0.0, h = 0.0;
    if (arguments.read("--origin", lon, lat, h))
    { p3.hasOrigin = true; p3.lonDeg = lon; p3.latDeg = lat; p3.heightM = h; }

    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2) { printShortUsage(arguments, "save3dtiles"); return 1; }
    // Oblique-photography style: several root tiles may be given (top-level NxM grid);
    // all positional arguments except the last are root files, the last is the output dir
    std::vector<std::string> roots(pos.begin(), pos.end() - 1);
    osg::ref_ptr<osgVerse::SaveScene3dtiles> saver = new osgVerse::SaveScene3dtiles;
    saver->setParameters(p3);
    if (!saver->run(roots, pos.back()))
    { std::cout << "[Error] 3D Tiles export failed\n"; return 1; }
    std::cout << saver->getNumTiles() << " tiles exported, tileset: "
              << saver->getTilesetFileName() << "\n";
    if (noView) return 0;

    osg::ref_ptr<osg::Node> tilesetNode =
        osgDB::readNodeFile(saver->getTilesetFileName() + ".verse_tiles");
    if (!tilesetNode.valid())
    { std::cout << "[Error] Cannot reload tileset.json\n"; return 1; }
    return viewScene(tilesetNode.get(), 1.0f, "");
}

static int runOptimize(osg::ArgumentParser& arguments, const std::string& command)
{
    bool withDraco = arguments.read("--enable-draco");
    bool withKtx = !arguments.read("--disable-ktx");
    bool gpuMerge = !arguments.read("--cpu-merge");

    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2) { printShortUsage(arguments, command); return 1; }

    osg::ref_ptr<osgVerse::TileOptimizer> opt = new osgVerse::TileOptimizer(pos[1]);
    if (!opt->prepare(pos[0], "([+-]?\\d+)", withDraco, withKtx, gpuMerge)) return 1;
    opt->setUseThreads(10);
    if (command == "adj") return opt->processAdjacency(2, 2) ? 0 : 1;
    return opt->processGroundLevel(2, 2) ? 0 : 1;
}

static int runBatchOptimize(osg::ArgumentParser& arguments)
{
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 3)
    {
        std::cout << "Usage: " << arguments.getApplicationName()
                  << " opt <src_prefix> <db_base> <root_file>\n";
        return 1;
    }
    std::string prefix = pos[0], dbBase = pos[1], outputFile = pos[2];
    bool savingToDB = (dbBase.find("://") != dbBase.npos);

    osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform;
    root->setName("PlodGridRoot");

    ghc::filesystem::path dir(prefix);
    for (auto itr : ghc::filesystem::directory_iterator(dir))
    {
        const ghc::filesystem::path& file = itr.path();
        std::cout << file.filename().string() << "..........\n";
        if (!itr.is_directory()) continue;

        std::string dirName = file.filename().string();
        if (dirName.empty() || dirName[0] == '.') continue;
        std::string rootTileName = prefix + dirName + "/" + dirName + ".osgb";

        osgDB::DirectoryContents osgbFiles = osgDB::getDirectoryContents(prefix + dirName);
        ThreadPool pool(std::thread::hardware_concurrency());
        for (size_t i = 0; i < osgbFiles.size(); ++i)
        {
            std::string fileName = osgbFiles[i];
            if (fileName.empty() || fileName[0] == '.') continue;
            pool.enqueue([=]() { processFile(prefix, dirName, dbBase, fileName, savingToDB); });
        }

        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(rootTileName);
        if (node.valid())
        {
            osg::ref_ptr<osg::PagedLOD> plod = new osg::PagedLOD;
            plod->setDatabasePath(dbBase);
            plod->setCenterMode(osg::LOD::USER_DEFINED_CENTER);
            plod->setCenter(node->getBound().center());
            plod->setRadius(node->getBound().radius());
            plod->addChild(new osg::Node);
            plod->setFileName(1, dirName + "/" + dirName + ".osgb");
            plod->setRangeMode(osg::LOD::DISTANCE_FROM_EYE_POINT);
            plod->setRange(0, 150000.0f, FLT_MAX);
            plod->setRange(1, 0.0f, 150000.0f);
            plod->setName(dirName);
            root->addChild(plod.get());
            std::cout << dirName << " added..." << std::endl;
        }
        else
            std::cout << "[Error] no root tile: " << rootTileName << std::endl;
    }
    return osgDB::writeNodeFile(*root, outputFile) ? 0 : 1;
}

static int runOptimizeSingle(osg::ArgumentParser& arguments)
{
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.empty())
    {
        std::cout << "Usage: " << arguments.getApplicationName()
                  << " opt-single <file> [output_extension]\n";
        return 1;
    }

    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(pos[0]);
    if (!node.valid()) { std::cout << "[Error] Cannot read " << pos[0] << "\n"; return 1; }

    GeomCompressor rdp;
    rdp.setTraversalMode(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN);
    node->accept(rdp);

    osgVerse::TextureOptimizer opt(true, "optimize_tex_" + nanoid::generate(8));
    opt.setGeneratingMipmaps(true); opt.setAutoResizingTextures(true); node->accept(opt);

    osg::ref_ptr<osgDB::Options> options = new osgDB::Options("WriteImageHint=IncludeFile");
    options->setPluginStringData("UseBASISU", "1");
    std::string outExt = (pos.size() > 1) ? pos[1] : "osgb";
    osgDB::writeNodeFile(*node, pos[0] + "_opt." + outExt, options.get());
    opt.deleteSavedTextures();
    std::cout << "Optimization finished\n";
    return 0;
}

static int runArchive(osg::ArgumentParser& arguments)
{
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2)
    {
        std::cout << "Usage: " << arguments.getApplicationName()
                  << " archive <input_model> <archive_file>\n";
        return 1;
    }

    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(pos[0]);
    osg::ref_ptr<osgDB::Archive> archive =
        osgDB::openArchive(pos[1], osgDB::Archive::CREATE, 4096);
    if (!archive.valid())
    {
        OSG_WARN << "Archive creating failed: " << pos[1] << "\n";
        return 1;
    }
    if (node.valid()) archive->writeNode(*node, pos[0]);
    archive->close();
    return 0;
}

/* The osgb reader stores the directory it read a file from in every PagedLOD,
   which would pin imported tiles to the source folder. Clear it so the target
   database URL (pushed through the options while reading) is used instead. */
struct ClearDatabasePath : public osg::NodeVisitor
{
    ClearDatabasePath() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN) {}
    virtual void apply(osg::PagedLOD& plod)
    {
        plod.setDatabasePath(""); plod.setDatabaseOptions(NULL);
        traverse(plod);
    }
};

/* Copy an existing tiled dataset into a database (or any other archive target)
   without re-tiling. Tiles are re-serialized with their textures embedded by
   default; with --external-textures the original relative texture references are
   kept and the texture files are copied byte for byte (KTX pass-through). */
static int runImport(osg::ArgumentParser& arguments)
{
    bool externalTextures = arguments.read("--external-textures");
    bool noTextures = arguments.read("--no-textures");
    bool transcodeTextures = arguments.read("--transcode-textures");
    osg::ref_ptr<osgDB::Options> baseOptions = new osgDB::Options;
    std::string optionText;
    while (arguments.read("--plugin-option", optionText))
    {
        size_t eq = optionText.find('=');
        if (eq != std::string::npos)
            baseOptions->setPluginStringData(optionText.substr(0, eq), optionText.substr(eq + 1));
    }
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.size() < 2)
    {
        std::cout << "Usage: " << arguments.getApplicationName()
                  << " import <src_dir> <db_base> [--external-textures] [--no-textures]"
                     " [--transcode-textures]\n";
        return 1;
    }

    std::string srcDir = pos[0], dbBase = pos[1];
    if (dbBase.empty() || dbBase[dbBase.size() - 1] != '/') dbBase += '/';
    if (!osgDB::fileExists(srcDir))
    {
        std::cout << "[Error] Source directory does not exist: " << srcDir << "\n";
        return 1;
    }

    std::vector<std::string> files;
    ghc::filesystem::path root(srcDir);
    for (auto itr : ghc::filesystem::recursive_directory_iterator(root))
    {
        if (!itr.is_regular_file()) continue;
        std::string rel = ghc::filesystem::relative(itr.path(), root).generic_string();
        if (rel.empty() || rel[0] == '.') continue;
        files.push_back(rel);
    }
    // Shared textures first: a partially completed import still has valid data
    std::sort(files.begin(), files.end(), [](const std::string& a, const std::string& b)
    {
        bool ta = (a.rfind("textures/", 0) == 0), tb = (b.rfind("textures/", 0) == 0);
        if (ta != tb) return ta;
        return a < b;
    });

    // Pseudo extension selects the database plugin that stores the file
    std::string scheme = osgDB::getServerProtocol(dbBase), pseudo;
    if (scheme == "mongodb") pseudo = ".verse_mongodb";
    else if (scheme == "leveldb") pseudo = ".verse_leveldb";
    else if (scheme == "odbc") pseudo = ".verse_odbc";

    osgVerse::setReadingKtxFlag(osgVerse::ReadKtx_PassThrough, 1);
    size_t written = 0, skipped = 0, textures = 0;
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string& rel = files[i];
        std::string srcFile = osgDB::concatPaths(srcDir, rel);
        std::string ext = osgDB::getLowerCaseFileExtension(rel);
        std::string destUrl = dbBase + rel + pseudo;
        if (pseudo.empty()) osgDB::makeDirectoryForFile(destUrl);

        bool isModel = (ext == "osgb" || ext == "osgt" || ext == "osg" || ext == "osgx" || ext == "ive");
        bool isTexture = (ext == "ktx" || ext == "verse_ktx" || ext == "dds" || ext == "png" ||
                          ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "tga");
        if (isModel)
        {
            osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(srcFile);
            if (!node.valid()) { ++skipped; continue; }
            ClearDatabasePath clear; node->accept(clear);

            osg::ref_ptr<osgDB::Options> options =
                static_cast<osgDB::Options*>(baseOptions->clone(osg::CopyOp::SHALLOW_COPY));
            // findDataFile() for the embedded textures is resolved against the
            // source tile directory (external references are relative to it).
            options->getDatabasePathList().push_back(osgDB::getFilePath(srcFile));
            options->setPluginStringData("WriteImageHint",
                externalTextures ? "UseExternal" : "IncludeFile");
            if (osgDB::writeNodeFile(*node, destUrl, options.get())) ++written;
            else ++skipped;
        }
        else if (isTexture && externalTextures && !noTextures)
        {
            // Textures live at the key the tile references; KTX keeps the ".verse_ktx"
            // pseudo suffix. By default the payload is copied byte for byte, keeping the
            // compact BasisU data. --transcode-textures decodes it once here (BasisU ->
            // DXT/KTX1) so the viewer no longer pays the per-texture CPU transcode.
            if (ext == "ktx") destUrl = dbBase + rel + ".verse_ktx" + pseudo;
            osg::ref_ptr<osg::Image> image;
            if (transcodeTextures && ext == "ktx")
            {
                std::vector<osg::ref_ptr<osg::Image>> images =
                    osgVerse::loadKtx(srcFile, baseOptions.get());
                if (!images.empty()) image = images[0];
            }
            else
                image = osgDB::readImageFile(srcFile, baseOptions.get());
            if (image.valid() && osgDB::writeImageFile(*image, destUrl, baseOptions.get())) ++textures;
        }
    }
    osgVerse::setReadingKtxFlag(osgVerse::ReadKtx_PassThrough, 0);

    std::cout << "Imported " << written << " model files";
    if (!externalTextures) std::cout << " (textures embedded)";
    else std::cout << ", " << textures << " texture files";
    if (skipped > 0) std::cout << ", skipped " << skipped;
    std::cout << " -> " << dbBase << "\n";
    return (written > 0) ? 0 : 1;
}

static int runView(osg::ArgumentParser& arguments, int startIndex)
{
    float lodScale = 1.0f; arguments.read("--lod-scale", lodScale);
    std::string pathfile; arguments.read("-p", pathfile);

    std::vector<std::string> pos = gatherPositional(arguments, startIndex);
    if (pos.empty())
    {
        std::cout << "Nothing to view. Run with --help for usage.\n";
        return 1;
    }

    osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform;
    root->setName("PlodGridRoot");
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFiles(pos);
    if (!node.valid()) { std::cout << "[Error] No file could be loaded\n"; return 1; }
    root->addChild(node.get());
    return viewScene(root.get(), lodScale, pathfile);
}

static int runVerify(osg::ArgumentParser& arguments, bool gaussian)
{
    std::vector<std::string> pos = gatherPositional(arguments);
    if (pos.empty())
    {
        printShortUsage(arguments, gaussian ? "verify-gaussian" : "verify");
        return 1;
    }

    std::string rootName;
    if (pos.size() > 1)
    {
        rootName = pos[1];
        if (osgDB::getLowerCaseFileExtension(rootName).empty()) rootName += ".osgb";
    }
    else if (gaussian)
        rootName = findGaussianRootFile(pos[0], "GaussianTile_+000_+000");
    else
    {
        rootName = "Tile_root.osgb";  // multi-root grid entry (base + all pyramids)
        if (!osgDB::fileExists(osgDB::concatPaths(pos[0], rootName)))
            rootName = "Tile_+000_+000.osgb";  // flat single-pyramid datasets
    }
    bool checkBorders = !arguments.read("--no-border-check");
    return gaussian ? verifyGaussianTiles(pos[0], rootName)
                    : verifyTiles(pos[0], rootName, checkBorders);
}

/* --------------------------------- usage ---------------------------------- */

static void setupUsage(osg::ArgumentParser& arguments)
{
    osg::ref_ptr<osg::ApplicationUsage> usage = arguments.getApplicationUsage();
    usage->setApplicationName(arguments.getApplicationName());
    usage->setDescription(
        "Paging LOD toolkit. It creates tiled, LOD-ed osgb datasets scheduled with PagedLOD "
        "(both triangle meshes and 3D Gaussian splats), verifies them, and optimizes existing "
        "tile pyramids (adjacency LOD, ground levels, Draco/texture compression).");

    usage->setCommandLineUsage(
        arguments.getApplicationName() + " <command> [options]\n"
        "  create          Create a tiled osgb pyramid from a mesh scene (OsgbTileCreator)\n"
        "  gaussian        Create a tiled osgb pyramid from a 3DGS model (GaussianTileCreator)\n"
        "  verify          Check PagedLOD references and LOD border vertices of mesh tiles\n"
        "  verify-gaussian Check PagedLOD references and LOD splat chains of gaussian tiles\n"
        "  verify-3dtiles  Check b3dm contents of a tileset: BATCH_LENGTH vs user_data entries\n"
        "  b3dm-info       Dump b3dm header/tables and the first feature entries\n"
        "  adj             Build adjacency LODs of an existing tile pyramid (TileOptimizer)\n"
        "  top             Build ground level tiles of an existing tile pyramid (TileOptimizer)\n"
        "  opt             Batch re-save tiles with Draco geometry and optimized textures\n"
        "  opt-single      Re-save one file with Draco geometry and optimized textures\n"
        "  archive         Pack a model into an osgb archive\n"
        "  import          Copy an existing tile tree into a database (GridFS/LevelDB/SQLite)\n"
        "  view            View osgb/splat files (default when no command is given)");

    usage->addCommandLineOption("create <input_model> <output_dir> [options]",
        "Create tiles from any mesh scene, then open the result. Options: "
        "--tri-per-tile N (default 10000) --min-tris N (500) --max-level N (8) "
        "--lod-levels N (4) --min-lod-tris N (64) --lod-ratio R (0.5) "
        "--lod-max-error E (1.0) --pixel P (512) --no-weld --draco --octree --no-view. "
        "--lod-keep-all simplifies every object without dropping small parts (keeps cut "
        "borders intact for continuous architectural meshes). "
        "--keep-ktx-payload re-embeds the original KTX2/BasisU texture payload unchanged "
        "(PBR datasets keep their compressed textures instead of DXT copies). "
        "--textures-external writes each unique texture once into <out>/textures and lets "
        "all tiles reference it, instead of embedding one copy per tile and LOD level. "
        "--no-auto-snap disables automatic whole-object assignment for BIM-like scenes "
        "(many small independent objects); --object-snap-tris/--object-snap-size set "
        "explicit snapping limits. "
        "Object-preserving mode (BIM/RVT): --object-properties copies ancestor UserData, "
        "element name and the MetadataJSON user value onto every tile Drawable; "
        "--object-snap-tris N keeps objects with <= N triangles whole (not cut by a plane); "
        "--object-snap-size S keeps objects smaller than S metres whole; --bim-metadata asks "
        "the BIM reader for MetadataJSON (on by default in the plugin); --max-roots N stops "
        "after N top-level pyramids (incremental generation / huge-model testing); "
        "--parent-tris N (10000) is the triangle budget of internal-node proxy content, "
        "0 keeps the old whole-subtree inline content (very large root tiles). "
        "--footprint-boost B (1.0) ranks large objects (terrain, shells) first in "
        "coarse LODs and adds B*footprintRatio to their PagedLOD load priority; "
        "0 disables the priority boost. "
        "--base-budget N (150000) is the triangle budget of the global persistent "
        "base layer written to <out>/Tile_root.osgb, which also pages every top-grid "
        "root (single entry point); --no-base-layer disables it. "
        "Each top-grid pyramid is written into its own subdirectory "
        "(<out>/Tile_+000_+000/Tile_+000_+000.osgb ...), with shared textures kept at "
        "<out>/textures; --no-tile-subdirs restores the flat layout. "
        "Top-level NxM grid (oblique-photography style, shared with vector/gaussian): "
        "--top-grid auto|geo|manual|single (default single) --top-per-root N (auto mode "
        "item count per root) --top-grid-manual X Y (manual mode) --geo-cell LON LAT "
        "(geo mode cell size in degrees). "
        "3D Tiles export: --3dtiles <dir> converts every tile to b3dm (GLB, Z-up, declared "
        "by asset.gltfUpAxis) with tileset.json; --origin <lon> <lat> <h> adds an "
        "ENU->ECEF transform for georeferencing; --3dtiles-osgb keeps osgb tile URIs "
        "instead of b3dm conversion; --batch-table writes a b3dm batch table with one "
        "\"user_data\" entry per Drawable (BIM properties, _BATCHID per node); "
        "--batch-table-name KEY overrides the array name.");
    usage->addCommandLineOption("gaussian <input_splats> <output_dir> [options]",
        "Create tiles from a 3D Gaussian model (ply/splat/spz/ksplat/sog/lcc/lcc2), then open "
        "the result. Splats are cut by center (quadtree in X/Y, or --octree for X/Y/Z) and "
        "each LOD level is produced by splat simplification (GaussianSimplifier). Options: "
        "--splats-per-tile N (200000) --min-splats N (4096) --max-level N (8) "
        "--lod-levels N (4) --min-lod-splats N (2048) --lod-ratio R (0.5) "
        "--merge-cap R (0.5) --opacity-cut A (0.02) --k-neighbors N (16) --pixel P (512) "
        "--threads N (0=OpenMP default) --no-lod --octree --verbose --no-view "
        "--format <ext> (payload: osgb, spz, splat, ksplat, ply; default osgb). "
        "With a gaussian format the PagedLOD graph is still small osgb index files while "
        "every splat tile uses <ext>; 'splat' drops SH>0 (no view-dependent color); 'sog' "
        "is read-only in this build. --no-stream disables the row-streaming PLY reader "
        "(used by default for huge PLY inputs to avoid multi-GB IR/scene overhead). "
        "--lcc2 also writes meta.lcc2, an LCC2 JSON index over the payload files that can "
        "be opened directly by the 3DGS reader (requires --format spz/splat/ksplat/ply, "
        "single root only). "
        "Top-level NxM grid: --top-grid auto|geo|manual|single --top-per-root N "
        "--top-grid-manual X Y --geo-cell LON LAT. "
        "3D Tiles export: --3dtiles <dir> writes a tileset.json referencing the tiles as "
        "osgb content (osgVerse-native; use --origin <lon> <lat> <h> for ENU->ECEF "
        "georeferencing).");
    usage->addCommandLineOption("vector <input_features> <output_dir> [options]",
        "Create tiles from a vector feature collection (shp / FeatureCollection osgb), then "
        "open the result. Features are split by a quadtree over feature bounds; those "
        "crossing a tile boundary are clipped (polygons: Sutherland-Hodgman, lines: segment "
        "clipping) and duplicated into neighbours expanded by a buffer, tippecanoe style. "
        "Attributes (DBF fields) are kept as UserValues on each per-feature geometry. "
        "Geographic degree input is converted to local ENU meters (origin recorded as the "
        "'OriginLLA' UserValue on every tile). Options: --feats-per-tile N (200) "
        "--max-level N (6) --pixel P (512) --buffer R (0.02) --with-features (also write a "
        "FeatureCollection osgt per leaf) --no-view. Top-level NxM grid: --top-grid "
        "auto|geo|manual|single --top-per-root N --top-grid-manual X Y --geo-cell LON LAT "
        "(geo mode aligns to a lon/lat grid in degree space). 3D Tiles export: "
        "--3dtiles <dir> --origin <lon> <lat> <h> (georeference the tileset with an "
        "ENU->ECEF transform).");
    usage->addCommandLineOption("verify <tile_dir> [root_name]",
        "Load the root tile (default Tile_+000_+000.osgb), follow every PagedLOD reference and "
        "report unreadable files, shared cut-plane vertices across leaf tiles and whether all "
        "LOD levels keep those border vertices. --no-border-check skips the border test, which "
        "can report false positives when object snapping makes vertex positions coincide "
        "across tiles.");
    usage->addCommandLineOption("verify-gaussian <tile_dir> [root_name]",
        "Load the root gaussian tile (default GaussianTile_+000_+000.osgb, or the payload "
        "root when --format was used), follow every PagedLOD reference and check that each "
        "LOD chain has a monotonic splat count and that no payload file is empty.");
    usage->addCommandLineOption("verify-3dtiles <tileset.json | tile_dir>",
        "Walk every content URI of the tileset and check its b3dm header: BATCH_LENGTH must "
        "be > 0 and equal to the number of user_data batch-table entries. Prints the first "
        "feature identities; exit code 1 on any bad tile.");
    usage->addCommandLineOption("b3dm-info <file.b3dm...> [--read]",
        "Dump b3dm header sizes, BATCH_LENGTH, the number of user_data entries and the "
        "identity fields (guid/name/category/level/typeName) of the first entries. "
        "--read also loads the tile through the verse_tiles reader and reports how many "
        "geometries ended up with a MetadataJSON user value.");
    usage->addCommandLineOption("adj <src_dir> <dst_dir> [options]",
        "Build adjacency LODs from neighbouring tiles of an existing pyramid. Options: "
        "--enable-draco --disable-ktx --cpu-merge");
    usage->addCommandLineOption("top <src_dir> <dst_dir> [options]",
        "Build ground level tiles from an existing pyramid. Options: "
        "--enable-draco --disable-ktx --cpu-merge");
    usage->addCommandLineOption("opt <src_prefix> <db_base> <root_file>",
        "Re-save every tile under <src_prefix>/<dir>/ (Draco geometry + BasisU textures) into "
        "<db_base>/<dir>/ and write a parent scene containing one PagedLOD per directory. "
        "Set <db_base> to 'leveldb://xxx.db/' to store tiles in a database.");
    usage->addCommandLineOption("opt-single <file> [output_extension]",
        "Re-save a single file with Draco geometry and optimized inline textures (default "
        "output extension: osgb).");
    usage->addCommandLineOption("archive <input_model> <archive_file>",
        "Create an osgb archive (osgDB::Archive) containing the given model.");
    usage->addCommandLineOption("import <src_dir> <db_base> [--external-textures] "
                                "[--plugin-option key=value]",
        "Copy an existing tiled dataset tree into a database without re-tiling. Every "
        "osgb/osgt/osg file is re-saved under <db_base>/<relative path> (textures embedded "
        "by default); --external-textures keeps the original relative texture references "
        "and copies the texture files byte for byte (KTX pass-through). --plugin-option "
        "forwards a reader/writer option (repeatable). Examples: "
        "import ./tiles mongodb://127.0.0.1:27017/osgverse/ ; "
        "import ./tiles leveldb://osgverse.db/ ; import ./tiles odbc://tiles.sqlite/ "
        "--plugin-option Connector=sqlite");
    usage->addCommandLineOption("view <files...> [options]",
        "Open one or more osgb/splat files in a PagedLOD viewer. Options: "
        "--lod-scale S (1.0) -p <animation_path>");
    usage->addCommandLineOption("--help | -h", "Print this help message.");
}

}  // namespace

int main(int argc, char** argv)
{
    initRuntime(argc, argv);
    osgVerse::updateOsgBinaryWrappers();

    // Windows narrow argv is ACP-encoded by the CRT startup. Normalize every
    // argument to UTF-8 (the encoding all osgVerse file APIs assume), otherwise
    // only the read path (GlobalReadFileCallback) would recover non-ASCII file
    // names and every output path would be garbled or rejected.
    std::vector<std::string> argStorage; argStorage.reserve(argc);
    for (int i = 0; i < argc; ++i)
    {
        argStorage.push_back(osgVerse::Utf8StringValidator::convert(argv[i] ? argv[i] : ""));
        argv[i] = &argStorage.back()[0];
    }

    osg::ArgumentParser arguments(&argc, argv);
    setupUsage(arguments);
    bool help = arguments.read("--help") || arguments.read("-h");
    if (help || arguments.argc() < 2)
    {
        osg::ApplicationUsage* usage = arguments.getApplicationUsage();
        if (!usage->getDescription().empty()) std::cout << usage->getDescription() << "\n\n";
        usage->write(std::cout);
        return 1;
    }

    std::string command = arguments.argv()[1];
    if (command == "create") return runCreate(arguments);
    if (command == "gaussian") return runGaussian(arguments);
    if (command == "vector") return runVector(arguments);
    if (command == "save3dtiles") return runSave3dtiles(arguments);
    if (command == "verify") return runVerify(arguments, false);
    if (command == "verify-gaussian") return runVerify(arguments, true);
    if (command == "verify-3dtiles") return runVerify3dtiles(arguments);
    if (command == "b3dm-info") return runB3dmInfo(arguments);
    if (command == "adj" || command == "top") return runOptimize(arguments, command);
    if (command == "opt") return runBatchOptimize(arguments);
    if (command == "opt-single") return runOptimizeSingle(arguments);
    if (command == "archive") return runArchive(arguments);
    if (command == "import") return runImport(arguments);
    if (command == "view") return runView(arguments, 2);

    // Backward-compatible default: no explicit command, view the given files
    if (command.find('/') != std::string::npos || command.find('.') != std::string::npos)
        return runView(arguments, 1);

    std::cout << "Unknown command: " << command << "\nRun with --help for usage.\n";
    return 1;
}
