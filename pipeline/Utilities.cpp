#include <osg/io_utils>
#include <osg/Version>
#include <osg/Vec2>
#include <osg/ComputeBoundsVisitor>
#include <osg/FrameBufferObject>
#include <osg/RenderInfo>
#include <osg/GLExtensions>
#include <osg/StateSet>
#include <osg/TextureBuffer>
#include <osg/TriangleIndexFunctor>
#include <osg/Geometry>
#include <osg/PolygonMode>
#include <osg/Geode>
#include <osg/DisplaySettings>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/ConvertUTF>
#include <osgUtil/DelaunayTriangulator>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>
#include <chrono>
#include <codecvt>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <array>
#include <random>
#include <thread>
#if defined(_OPENMP)
#   include <omp.h>
#endif

#include <backward.hpp>
#include <tinycolormap.hpp>
#include <heatmap.h>
#if !defined(WIN32) && !defined(_WIN32)
# if defined(OSG_GL3_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE)
#   define VERSE_USE_LIGHTMAPPER 1
#   define LIGHTMAPPER_IMPLEMENTATION
#   include <lightmapper.h>
# endif
#endif
#include <mikktspace.h>
#include <PoissonGenerator.h>
#include <normalmap/normalmapgenerator.h>
#include <normalmap/specularmapgenerator.h>
#ifdef VERSE_WINDOWS
#   include <windows.h>
#endif
#if defined(__EMSCRIPTEN__)
#   include <emscripten/html5.h>
#endif

#include <modeling/Utilities.h>
#include "ShaderLibrary.h"
#include "Pipeline.h"
#include "Global.h"
#include "Utilities.h"
using namespace osgVerse;

#ifdef VERSE_ENABLE_OPTIMUS_NVGPU
#  if defined(_WIN32) || defined(WIN32)
extern "C"
{
    _declspec(dllexport) unsigned long NvOptimusEnablement = 1;
    _declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#  endif
#endif

#define APPLY_PROGRAM(ss, vsCode, fsCode) { \
    osg::Shader* vs = new osg::Shader(osg::Shader::VERTEX, vsCode); \
    osg::Shader* fs = new osg::Shader(osg::Shader::FRAGMENT, fsCode); \
    int cxtVer = 0, glslVer = 0; guessOpenGLVersions(cxtVer, glslVer); \
    osg::ref_ptr<osg::Program> prog = new osg::Program; \
    Pipeline::createShaderDefinitions(vs, cxtVer, glslVer); prog->addShader(vs); \
    Pipeline::createShaderDefinitions(fs, cxtVer, glslVer); prog->addShader(fs); \
    ss->setAttributeAndModes(prog.get()); }

#define BACKWARD_MESSAGE(msg, n) \
    { backward::Printer printer; backward::StackTrace st; st.load_here(n); st.skip_n_firsts(2); \
      std::stringstream ss; ss << std::string(15, '#') << "\n"; printer.print(st, ss); \
      msg += ss.str() + std::string(15, '#') + "\n"; }

#ifndef GL_GEOMETRY_SHADER
#   define GL_GEOMETRY_SHADER  0x8DD9
#endif

/* The four global directories below are defined in a translation unit that is compiled into
   several libraries (this module is built as a static library and then linked into more than
   one shared library, e.g. osgVerseReaderWriter and osgVerseWrappers). A plain
   `std::string BASE_DIR;` would therefore exist once per library, and every library would
   construct and register a destructor for the same (preempted) object on load, so the object
   is destroyed more than once at exit and its heap buffer freed twice, which glibc reports as
   "double free or corruption (!prev)". Keeping the instances on the heap and exposing them
   through references removes the destructor registration; the few bytes involved are
   intentionally leaked once per library. */
namespace
{
    struct GlobalDirectoryStrings
    {
        std::string base, shader, skybox, misc;
        GlobalDirectoryStrings(const std::string& b)
            : base(b), shader(b + "/shaders/"), skybox(b + "/skyboxes/"), misc(b + "/misc/") {}
    };

    GlobalDirectoryStrings& globalDirectoryStrings()
    {
#if defined(VERSE_MSVC)
#   if defined(INSTALL_PATH_PREFIX)
        static GlobalDirectoryStrings* s_instance = new GlobalDirectoryStrings(INSTALL_PATH_PREFIX);
#   else
        static GlobalDirectoryStrings* s_instance = new GlobalDirectoryStrings("..");
#   endif
#elif defined(VERSE_WASM) || defined(VERSE_ANDROID) || defined(VERSE_IOS)
        static GlobalDirectoryStrings* s_instance = new GlobalDirectoryStrings("/assets");
#else
        static GlobalDirectoryStrings* s_instance = new GlobalDirectoryStrings("..");
#endif
        return *s_instance;
    }
}

std::string& BASE_DIR = globalDirectoryStrings().base;
std::string& SHADER_DIR = globalDirectoryStrings().shader;
std::string& SKYBOX_DIR = globalDirectoryStrings().skybox;
std::string& MISC_DIR = globalDirectoryStrings().misc;
static int g_argumentCount = 0;

static std::string refreshGlobalDirectories(const std::string& base)
{
    BASE_DIR = base;
    SHADER_DIR = BASE_DIR + "/shaders/";
    SKYBOX_DIR = BASE_DIR + "/skyboxes/";
    MISC_DIR = BASE_DIR + "/misc/";
    return base + std::string("/bin/");
}

static osg::Camera* createImageCamera(osg::Image* image, const osg::BoundingBox& bbox)
{
    osg::ref_ptr<osg::Camera> camera = new osg::Camera;
    camera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
    camera->setClearMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    camera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
    camera->setRenderOrder(osg::Camera::PRE_RENDER);
    camera->setViewport(0, 0, image->s(), image->t());
    camera->attach(osg::Camera::COLOR_BUFFER0, image);

    float zn = bbox.zMin(), zf = bbox.zMax(); if (zf <= zn) zf = zn + 10.0f;
    osg::Vec3 center = bbox.center(); center.z() = zf;
    camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
    camera->setProjectionMatrix(osg::Matrix::ortho(
        bbox.xMin() - center.x(), bbox.xMax() - center.x(),
        bbox.yMin() - center.y(), bbox.yMax() - center.y(), zn, zf));
    camera->setViewMatrix(osg::Matrix::lookAt(center, bbox.center(), osg::Y_AXIS));
    return camera.release();
}

static void setupOffscreenCamera(osg::Camera* camera, osg::Image* image)
{
    camera->setViewport(0, 0, image->s(), image->t());
    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0;
    traits->width = image->s(); traits->height = image->t();
    traits->doubleBuffer = false; traits->pbuffer = true;
    osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits.get());
    camera->setGraphicsContext(gc);
}

static void advanceImageViewer(osgViewer::Viewer* viewer0, osg::Node* node, osg::Image* image, bool keepHostTex)
{
    osg::ref_ptr<osgViewer::Viewer> viewer = viewer0;
    if (!viewer) { viewer = new osgViewer::Viewer; setupOffscreenCamera(viewer->getCamera(), image); }
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer->getCamera()->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(node); viewer->setSceneData(root.get());
    if (keepHostTex)
    {
        osgVerse::HostTextureReserver reserver; root->accept(reserver); reserver.set(true);
        for (int i = 0; i < 2; ++i) viewer->frame(); reserver.set(false);
    }
    else
        for (int i = 0; i < 2; ++i) viewer->frame();
}

GlobalReadFileCallback::GlobalReadFileCallback(const osgVerse::InitParameters& params)
{
    nodeOptimizer = params.nodeOptimizer;
    gaussianSorter = params.gaussianSorter;
}

osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::openArchive(
        const std::string& f, osgDB::ReaderWriter::ArchiveStatus status,
        unsigned int indexBlockSizeHint, const osgDB::Options* useObjectCache)
{
    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                        : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    return osgDB::ReadFileCallback::openArchive(file, status, indexBlockSizeHint, useObjectCache);
}

osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::readObject(const std::string& f, const osgDB::Options* opt)
{
    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                        : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    return osgDB::ReadFileCallback::readObject(file, opt);
}

osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::readImage(const std::string& f, const osgDB::Options* opt)
{
    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                        : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    return osgDB::ReadFileCallback::readImage(file, opt);
}

osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::readHeightField(const std::string& f, const osgDB::Options* opt)
{
    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                        : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    return osgDB::ReadFileCallback::readHeightField(file, opt);
}

osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::readNode(const std::string& f, const osgDB::Options* opt)
{
    osg::ref_ptr<osgDB::Options> localOpt = const_cast<osgDB::Options*>(opt);
    if (gaussianSorter.valid() && !gaussianSorter->readOptions.empty())
    {
        std::map<std::string, std::string>::iterator it = gaussianSorter->readOptions.begin();
        if (!localOpt) localOpt = new osgDB::Options;
        for (; it != gaussianSorter->readOptions.end(); ++it)
            localOpt->setPluginStringData(it->first, it->second);
    }

    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                     : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    osgDB::ReaderWriter::ReadResult rr = osgDB::ReadFileCallback::readNode(file, localOpt.get());

    osg::Node* resultNode = rr.getNode();
    if (resultNode)
    {
        if (nodeOptimizer.valid())
        {
            nodeOptimizer->removeFixedFunctionData(*resultNode);
            nodeOptimizer->createTangentArray(*resultNode);
            // Share textures/images before merging so duplicated materials of the new scene
            // reuse existing GPU textures (no-op unless SharingTextures is enabled)
            nodeOptimizer->shareTextures(*resultNode);
            nodeOptimizer->mergeMultipleGeometries(*resultNode);
        }
        if (gaussianSorter.valid())
            gaussianSorter->registerGaussianObjects(*resultNode);
    }
    return rr;
}

osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::readShader(const std::string& f, const osgDB::Options* opt)
{
    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                        : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    return osgDB::ReadFileCallback::readShader(file, opt);
}

#if OSG_VERSION_GREATER_THAN(3, 5, 0)
osgDB::ReaderWriter::ReadResult GlobalReadFileCallback::readScript(const std::string& f, const osgDB::Options* opt)
{
    std::string file = osgVerse::Utf8StringValidator::check(f) ? f
                        : osgDB::convertStringFromCurrentCodePageToUTF8(f);
    return osgDB::ReadFileCallback::readScript(file, opt);
}
#endif

namespace osgVerse
{
    std::string Utf8StringValidator::convert(const std::string& s)
    {
        return osgVerse::Utf8StringValidator::check(s) ? s :
               osgDB::convertStringFromCurrentCodePageToUTF8(s);
    }

    std::wstring Utf8StringValidator::convertW(const std::string& s)
    {
        return osgVerse::Utf8StringValidator::check(s) ? osgDB::convertUTF8toUTF16(s) :
               osgDB::convertUTF8toUTF16(osgDB::convertStringFromCurrentCodePageToUTF8(s));
    }

    GlobalReadFileCallback* getGlobalFileCallback()
    { return dynamic_cast<GlobalReadFileCallback*>(osgDB::Registry::instance()->getReadFileCallback()); }

    osg::ArgumentParser globalInitialize(int argc, char** argv, const InitParameters& params)
    {
        setlocale(LC_ALL, ".UTF8");
        //osg::setNotifyLevel(osg::NOTICE);
        if (!params.verseBaseDir.empty()) BASE_DIR = params.verseBaseDir;

        // Handle InitParameters in file callback
        osgDB::Registry::instance()->setReadFileCallback(new GlobalReadFileCallback(params));
        if (argv && argc > 0)
        {
            std::string path = osgDB::getFilePath(argv[0]);
            osgDB::setCurrentWorkingDirectory(path);
        }

#if defined(VERSE_WASM) || defined(VERSE_ANDROID) || defined(VERSE_IOS)
        // anything to do here?
        OSG_NOTICE << "[osgVerse] WebAssembly pipeline initialization." << std::endl;
#else
        std::string workingPath = BASE_DIR + std::string("/bin/");
        if (!osgDB::fileExists(workingPath))
            workingPath = refreshGlobalDirectories("..");

        if (!osgDB::fileExists(BASE_DIR + "/misc/") &&
            osgDB::fileExists(BASE_DIR + "/sdk/misc/"))
        {   // Development build trees keep binaries in build/bin while shaders, fonts
            // and other data are installed in build/sdk: fall back to that layout
            workingPath = refreshGlobalDirectories(BASE_DIR + "/sdk");
            OSG_NOTICE << "[osgVerse] Using installed data directory: " << BASE_DIR << std::endl;
        }

        if (!osgDB::fileExists(workingPath))
        {
            OSG_FATAL << "[osgVerse] Working directory " << workingPath
                      << " not found. Following work may fail." << std::endl;
        }
        else
            OSG_NOTICE << "[osgVerse] Working directory: " << workingPath << std::endl;

        osgDB::FilePathList& filePaths = osgDB::getLibraryFilePathList();
#   ifdef OSGPLUGIN_PREFIX
        filePaths.push_back(BASE_DIR + "/" + OSGPLUGIN_PREFIX);
#   endif
        filePaths.push_back(workingPath);
#endif
        ShaderLibrary::instance()->refreshModules(BASE_DIR + std::string("/shaders/"));

        osg::ref_ptr<osgDB::Registry> regObject = osgDB::Registry::instance();
#ifdef VERSE_STATIC_BUILD
        // anything to do here?
#else
        // Pre-load libraries to register web/streaming/database protocols
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_web"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_ms"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_odbc"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_leveldb"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_mongodb"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_ktx"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_mbtiles"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_lottie"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_ros"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("verse_iot"));
        regObject->loadLibrary(regObject->createLibraryNameForExtension("colmap"));
#endif
        regObject->addFileExtensionAlias("ept", "verse_ept");
        regObject->addFileExtensionAlias("las", "verse_points");
        regObject->addFileExtensionAlias("laz", "verse_points");
        regObject->addFileExtensionAlias("xyz", "verse_points");
        regObject->addFileExtensionAlias("pts", "verse_points");
        regObject->addFileExtensionAlias("pcd", "verse_points");
        regObject->addFileExtensionAlias("rcs", "verse_points");
        regObject->addFileExtensionAlias("rcp", "verse_points");
        regObject->addFileExtensionAlias("lgs", "verse_points");
        regObject->addFileExtensionAlias("lgsx", "verse_points");
        regObject->addFileExtensionAlias("ptg", "verse_points");
        regObject->addFileExtensionAlias("fls", "verse_points");
        regObject->addFileExtensionAlias("srf", "verse_points");
        regObject->addFileExtensionAlias("smf", "verse_points");
        regObject->addFileExtensionAlias("sbf", "verse_points");
        regObject->addFileExtensionAlias("e57", "verse_points");
        regObject->addFileExtensionAlias("ptx", "verse_points");
        regObject->addFileExtensionAlias("fbx", "verse_fbx");
        regObject->addFileExtensionAlias("vdb", "verse_vdb");
        regObject->addFileExtensionAlias("gltf", "verse_gltf");
        regObject->addFileExtensionAlias("glb", "verse_gltf");
        regObject->addFileExtensionAlias("vrm", "verse_gltf");
        regObject->addFileExtensionAlias("unitypackage", "verse_unity");
        regObject->addFileExtensionAlias("unity", "verse_unity");
        regObject->addFileExtensionAlias("prefab", "verse_unity");
        regObject->addFileExtensionAlias("usd", "verse_usd");
        regObject->addFileExtensionAlias("usda", "verse_usd");
        regObject->addFileExtensionAlias("usdc", "verse_usd");
        regObject->addFileExtensionAlias("usdz", "verse_usd");
        //regObject->addFileExtensionAlias("tiff", "verse_tiff");
        regObject->addFileExtensionAlias("json", "verse_tiles");
        regObject->addFileExtensionAlias("s3c", "verse_tiles");
        regObject->addFileExtensionAlias("stl", "verse_mesh");
        regObject->addFileExtensionAlias("terrain", "verse_terrain");
        regObject->addFileExtensionAlias("tms", "verse_tms");
        regObject->addFileExtensionAlias("hgt", "verse_raster");
        regObject->addFileExtensionAlias("bil", "verse_raster");
        regObject->addFileExtensionAlias("bip", "verse_raster");
        regObject->addFileExtensionAlias("bsq", "verse_raster");
        // "flt" is OSG's OpenFlight alias and "xyz" belongs to verse_points:
        // use the pseudo extension (dem.flt.verse_raster / grid.xyz.verse_raster) for those
        regObject->addFileExtensionAlias("ply", "verse_3dgs");
        regObject->addFileExtensionAlias("splat", "verse_3dgs");
        regObject->addFileExtensionAlias("spz", "verse_3dgs");
        regObject->addFileExtensionAlias("sog", "verse_3dgs");
        regObject->addFileExtensionAlias("lcc", "verse_3dgs");
        regObject->addFileExtensionAlias("lcc2", "verse_3dgs");
        regObject->addFileExtensionAlias("rad", "verse_3dgs");
        regObject->addFileExtensionAlias("radc", "verse_3dgs");
        regObject->addFileExtensionAlias("mvt", "verse_mvt");
        regObject->addFileExtensionAlias("pbf", "verse_mvt");
        regObject->addFileExtensionAlias("pmtiles", "verse_pmtiles");
        regObject->addFileExtensionAlias("shp", "verse_shp");
        regObject->addFileExtensionAlias("gpkg", "verse_gpkg");
        regObject->addFileExtensionAlias("geojson", "verse_geojson");
        regObject->addFileExtensionAlias("fgb", "verse_geojson");
        regObject->addFileExtensionAlias("kml", "verse_kml");
        regObject->addFileExtensionAlias("kmz", "verse_kml");
        regObject->addFileExtensionAlias("webp", "verse_webp");
        regObject->addFileExtensionAlias("ktx", "verse_ktx");
        regObject->addFileExtensionAlias("ktx2", "verse_ktx");
        regObject->addFileExtensionAlias("lottie", "verse_lottie");
        regObject->addFileExtensionAlias("exr", "verse_exr");
        regObject->addFileExtensionAlias("rseq", "verse_image");
        regObject->addFileExtensionAlias("jpg", "verse_image");
        regObject->addFileExtensionAlias("jpeg", "verse_image");
        regObject->addFileExtensionAlias("mp4", "verse_video");
        regObject->addFileExtensionAlias("m4v", "verse_video");
        // BIM formats (osgdb_bim, based on bim_reader)
        regObject->addFileExtensionAlias("ifc", "verse_bim");
        regObject->addFileExtensionAlias("ifczip", "verse_bim");
        regObject->addFileExtensionAlias("nwc", "verse_bim");
        regObject->addFileExtensionAlias("nwd", "verse_bim");
        regObject->addFileExtensionAlias("nwf", "verse_bim");
        regObject->addFileExtensionAlias("rvt", "verse_bim");
        regObject->addFileExtensionAlias("rfa", "verse_bim");
        regObject->addFileExtensionAlias("dwg", "verse_bim");
        regObject->addFileExtensionAlias("dxf", "verse_bim");
        regObject->addFileExtensionAlias("svf", "verse_bim");
        regObject->addFileExtensionAlias("dgn", "verse_bim");
        regObject->addFileExtensionAlias("sldprt", "verse_bim");
        regObject->addFileExtensionAlias("sldasm", "verse_bim");
        regObject->addFileExtensionAlias("slddrw", "verse_bim");
        regObject->addFileExtensionAlias("catpart", "verse_bim");
        regObject->addFileExtensionAlias("catproduct", "verse_bim");
        regObject->addFileExtensionAlias("catdrawing", "verse_bim");
        regObject->addFileExtensionAlias("step", "verse_bim");
        regObject->addFileExtensionAlias("stp", "verse_bim");
        regObject->addFileExtensionAlias("p21", "verse_bim");
        regObject->addFileExtensionAlias("iges", "verse_bim");
        regObject->addFileExtensionAlias("igs", "verse_bim");
        regObject->addFileExtensionAlias("db1", "verse_bim");
        regObject->addFileExtensionAlias("db2", "verse_bim");
        regObject->addFileExtensionAlias("dg", "verse_bim");
        regObject->addFileExtensionAlias("pla", "verse_bim");
        regObject->addFileExtensionAlias("pln", "verse_bim");
        regObject->addFileExtensionAlias("bimx", "verse_bim");
        regObject->addFileExtensionAlias("frag", "verse_bim");
        regObject->addFileExtensionAlias("skp", "verse_bim");
        regObject->addFileExtensionAlias("bag", "verse_ros");
        regObject->addFileExtensionAlias("rosbag", "verse_ros");
        regObject->addFileExtensionAlias("db3", "verse_ros");
        regObject->addFileExtensionAlias("mcap", "verse_ros");
        regObject->addFileExtensionAlias("iot", "verse_iot");
#if defined(VERSE_WASM) || defined(VERSE_ANDROID) || defined(VERSE_IOS)
        regObject->addFileExtensionAlias("png", "verse_image");
        regObject->addFileExtensionAlias("psd", "verse_image");
        regObject->addFileExtensionAlias("hdr", "verse_image");
#endif

#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
        osg::GraphicsContext::WindowingSystemInterfaces::Interfaces& interfaces =
            osg::GraphicsContext::getWindowingSystemInterfaces()->getInterfaces();
        std::vector<osg::GraphicsContext::WindowingSystemInterface*> wsiToRemove;
        bool hasSDL = false, hasGLFW = false;
        for (size_t i = 0; i < interfaces.size(); ++i)
        {
            const std::string& name = interfaces[i]->getName();
            if (name == "SDL") hasSDL = true; else if (name == "GLFW") hasGLFW = true;
            else wsiToRemove.push_back(interfaces[i].get());
        }

        if ((hasSDL || hasGLFW) && !wsiToRemove.empty())
        {
            for (size_t i = 0; i < wsiToRemove.size(); ++i)
                osg::GraphicsContext::getWindowingSystemInterfaces()->removeWindowingSystemInterface(wsiToRemove[i]);
        }

        if (hasSDL) OSG_NOTICE << "[osgVerse] SDL is ready for managing EGL windowing system" << std::endl;
        if (hasGLFW) OSG_NOTICE << "[osgVerse] GLFW is ready for managing EGL windowing system" << std::endl;
#endif

        g_argumentCount = argc;
        if (argc == 0) return osg::ArgumentParser(NULL, NULL);
        return osg::ArgumentParser(&g_argumentCount, argv);
    }
}

static std::uniform_real_distribution<float> randomFloats(0.0, 1.0);
static std::default_random_engine generator;

/// MikkTSpace & tangent-space generation utilities
struct MikkTSpaceHelper
{
    std::vector<unsigned int> _faceList;   // 3 vertex indices for each collected triangle
    osg::ref_ptr<osg::Vec4Array> _tangents;
    const osg::Vec3 *_positions, *_normals;
    const osg::Vec2* _texcoords;
    unsigned int _numVertices;
    bool _hasSharedVertices;

    MikkTSpaceHelper()
    :   _positions(NULL), _normals(NULL), _texcoords(NULL),
        _numVertices(0), _hasSharedVertices(false) {}

    void operator()(unsigned int i0, unsigned int i1, unsigned int i2)
    { _faceList.push_back(i0); _faceList.push_back(i1); _faceList.push_back(i2); }

    /** Cache geometry data so that MikkTSpace callbacks don't have to look into the geometry
        millions of times, and find out if any vertex is shared by more than one triangle */
    bool initialize(osg::Geometry* g)
    {
        osg::Vec3Array* va = static_cast<osg::Vec3Array*>(g->getVertexArray());
        osg::Vec3Array* na = static_cast<osg::Vec3Array*>(g->getNormalArray());
        osg::Vec2Array* ta = static_cast<osg::Vec2Array*>(g->getTexCoordArray(0));
        if (va == NULL || na == NULL || ta == NULL || _faceList.empty()) return false;

        _numVertices = va->size();
        if (_numVertices == 0 || _numVertices != na->size() || _numVertices != ta->size())
            return false;

        std::vector<bool> used(_numVertices, false);
        for (size_t i = 0; i < _faceList.size(); ++i)
        {
            const unsigned int index = _faceList[i];
            if (index >= _numVertices) return false;
            if (used[index]) { _hasSharedVertices = true; break; }
            used[index] = true;
        }

        _positions = &va->front(); _normals = &na->front(); _texcoords = &ta->front();
        _tangents = new osg::Vec4Array(_numVertices);
        return true;
    }

    /** Standard MikkTSpace algorithm, used when some vertices are shared by several triangles */
    bool generateMikktSpace(float angularThreshold)
    {
        SMikkTSpaceContext context; SMikkTSpaceInterface interfaceDesc;
        memset(&context, 0, sizeof(context)); memset(&interfaceDesc, 0, sizeof(interfaceDesc));
        interfaceDesc.m_getNumFaces = MikkTSpaceHelper::mikk_getNumFaces;
        interfaceDesc.m_getNumVerticesOfFace = MikkTSpaceHelper::mikk_getNumVerticesOfFace;
        interfaceDesc.m_getPosition = MikkTSpaceHelper::mikk_getPosition;
        interfaceDesc.m_getNormal = MikkTSpaceHelper::mikk_getNormal;
        interfaceDesc.m_getTexCoord = MikkTSpaceHelper::mikk_getTexCoord;
        interfaceDesc.m_setTSpaceBasic = MikkTSpaceHelper::mikk_setTSpaceBasic;
        interfaceDesc.m_setTSpace = NULL;

        context.m_pInterface = &interfaceDesc; context.m_pUserData = this;
        return genTangSpace(&context, angularThreshold) ? true : false;
    }

    /** Decide whether MikkTSpace is safe to run. Its degenerate-triangle epilogue is O(D * G)
        (D and G are the degenerate and good triangle counts), and a mesh whose UV mapping has
        zero area on most faces cannot produce a meaningful tangent space anyway. Huge CAD
        meshes easily hit both cases and make genTangSpace() look like an infinite loop. */
    bool shouldUseMikkTSpace() const
    {
        const size_t numFaces = _faceList.size() / 3;
        if (numFaces == 0) return false;
        const unsigned int* faces = &_faceList[0];
        size_t degeneratePos = 0, degenerateUV = 0;
        for (size_t f = 0; f < numFaces; ++f)
        {
            const unsigned int i0 = faces[f * 3], i1 = faces[f * 3 + 1], i2 = faces[f * 3 + 2];
            const osg::Vec3& p0 = _positions[i0];
            const osg::Vec3& p1 = _positions[i1];
            const osg::Vec3& p2 = _positions[i2];
            if ((p0.x() == p1.x() && p0.y() == p1.y() && p0.z() == p1.z()) ||
                (p0.x() == p2.x() && p0.y() == p2.y() && p0.z() == p2.z()) ||
                (p1.x() == p2.x() && p1.y() == p2.y() && p1.z() == p2.z()))
                ++degeneratePos;
            const osg::Vec2 duv1 = _texcoords[i1] - _texcoords[i0];
            const osg::Vec2 duv2 = _texcoords[i2] - _texcoords[i0];
            const float det = duv1[0] * duv2[1] - duv1[1] * duv2[0];
            if (!(fabsf(det) > 1e-20f)) ++degenerateUV;
        }
        const double d = (double)degeneratePos, g = (double)(numFaces - degeneratePos);
        if (d * g > 2.0e7) return false;
        if (degenerateUV * 2 > numFaces) return false;
        return true;
    }

    /** Linear-time fallback for indexed/shared meshes rejected by shouldUseMikkTSpace().
        Face tangents are accumulated per vertex from non-degenerate UV faces and orthogonalized
        against the vertex normal; vertices without usable UV faces get a stable perpendicular
        tangent. Unlike MikkTSpace there is no degenerate-triangle quadratic pass. */
    void generateAccumulatedTangents()
    {
        const size_t numFaces = _faceList.size() / 3;
        const unsigned int* faces = &_faceList[0];
        std::vector<osg::Vec3> sums(_numVertices, osg::Vec3(0.0f, 0.0f, 0.0f));
        std::vector<float> handednessSums(_numVertices, 0.0f);
        for (size_t f = 0; f < numFaces; ++f)
        {
            const unsigned int i0 = faces[f * 3], i1 = faces[f * 3 + 1], i2 = faces[f * 3 + 2];
            const osg::Vec2 duv1 = _texcoords[i1] - _texcoords[i0];
            const osg::Vec2 duv2 = _texcoords[i2] - _texcoords[i0];
            const float det = duv1[0] * duv2[1] - duv1[1] * duv2[0];
            if (!(fabsf(det) > 1e-20f)) continue;
            osg::Vec3 tangent = (_positions[i1] - _positions[i0]) * duv2[1] -
                                (_positions[i2] - _positions[i0]) * duv1[1];
            if (det < 0.0f) tangent = -tangent;
            const float handedness = (det > 0.0f) ? 1.0f : -1.0f;
            sums[i0] += tangent; sums[i1] += tangent; sums[i2] += tangent;
            handednessSums[i0] += handedness;
            handednessSums[i1] += handedness;
            handednessSums[i2] += handedness;
        }
        osg::Vec4* tangents = &(*_tangents)[0];
        for (unsigned int i = 0; i < _numVertices; ++i)
        {
            const osg::Vec3& n = _normals[i];
            osg::Vec3 t = sums[i] - n * (n * sums[i]);
            float len = t.length();
            if (len > 1e-12f) t /= len;
            else
            {
                osg::Vec3 axis = (fabsf(n[2]) < 0.9f) ? osg::Z_AXIS : osg::X_AXIS;
                t = axis ^ n; len = t.length();
                if (len > 1e-12f) t /= len; else t.set(1.0f, 0.0f, 0.0f);
            }
            const float handedness = (handednessSums[i] >= 0.0f) ? 1.0f : -1.0f;
            tangents[i].set(t[0], t[1], t[2], handedness);
        }
    }

    /** Fast path for non-indexed geometries ("triangle soup", which is very common for CAD/BIM
        exports): every vertex belongs to exactly one triangle, so the per-face tangent space is
        by definition the per-vertex one. This skips all welding/grouping work of MikkTSpace and
        only costs O(N) simple math. It is also safe to run over faces in parallel as different
        faces necessarily write different vertices. */
    void generateFastTangents()
    {
        const size_t numFaces = _faceList.size() / 3;
        const unsigned int* faces = &_faceList[0];
        const osg::Vec3* positions = _positions;
        const osg::Vec3* normals = _normals;
        const osg::Vec2* texcoords = _texcoords;
        osg::Vec4* tangents = &(*_tangents)[0];

#pragma omp parallel for schedule(static)
        for (long f = 0; f < (long)numFaces; ++f)
        {
            const unsigned int i0 = faces[f * 3], i1 = faces[f * 3 + 1], i2 = faces[f * 3 + 2];
            const osg::Vec2 duv1 = texcoords[i1] - texcoords[i0];
            const osg::Vec2 duv2 = texcoords[i2] - texcoords[i0];
            const float det = duv1[0] * duv2[1] - duv1[1] * duv2[0];

            osg::Vec3 tangent(0.0f, 0.0f, 0.0f);
            if (fabsf(det) > 1e-20f)
            {
                // first order derivatives, same as eq.18 in mikktspace.c; flipping for negative
                // UV orientation is what MikkTSpace does with its fS variable as well
                tangent = (positions[i1] - positions[i0]) * duv2[1] -
                          (positions[i2] - positions[i0]) * duv1[1];
                if (det < 0.0f) tangent = -tangent;
            }

            const float handedness = (det > 0.0f) ? 1.0f : -1.0f;
            for (int c = 0; c < 3; ++c)
            {
                const unsigned int index = faces[f * 3 + c];
                const osg::Vec3& n = normals[index];
                osg::Vec3 t = tangent - n * (n * tangent);
                float len = t.length();
                if (len > 1e-12f) t /= len;
                else   // degenerated triangle / UV: build an arbitrary tangent from the normal
                {
                    osg::Vec3 axis = (fabsf(n[2]) < 0.9f) ? osg::Z_AXIS : osg::X_AXIS;
                    t = axis ^ n; len = t.length();
                    if (len > 1e-12f) t /= len; else t.set(1.0f, 0.0f, 0.0f);
                }
                tangents[index].set(t[0], t[1], t[2], handedness);
            }
        }
    }

    static MikkTSpaceHelper* me(const SMikkTSpaceContext* pContext)
    { return static_cast<MikkTSpaceHelper*>(pContext->m_pUserData); }

    static int mikk_getNumFaces(const SMikkTSpaceContext* pContext)
    { return (int)(me(pContext)->_faceList.size() / 3); }

    static int mikk_getNumVerticesOfFace(const SMikkTSpaceContext* pContext, const int iFace)
    { return 3; }

    static void mikk_getPosition(const SMikkTSpaceContext* pContext, float fvPosOut[],
                                 const int iFace, const int iVert)
    {
        const MikkTSpaceHelper* self = me(pContext);
        const osg::Vec3& v = self->_positions[self->_faceList[iFace * 3 + iVert]];
        for (int i = 0; i < 3; ++i) fvPosOut[i] = v[i];
    }

    static void mikk_getNormal(const SMikkTSpaceContext* pContext, float fvNormOut[],
                               const int iFace, const int iVert)
    {
        const MikkTSpaceHelper* self = me(pContext);
        const osg::Vec3& v = self->_normals[self->_faceList[iFace * 3 + iVert]];
        for (int i = 0; i < 3; ++i) fvNormOut[i] = v[i];
    }

    static void mikk_getTexCoord(const SMikkTSpaceContext* pContext, float fvTexcOut[],
                                 const int iFace, const int iVert)
    {
        const MikkTSpaceHelper* self = me(pContext);
        const osg::Vec2& v = self->_texcoords[self->_faceList[iFace * 3 + iVert]];
        for (int i = 0; i < 2; ++i) fvTexcOut[i] = v[i];
    }

    static void mikk_setTSpaceBasic(const SMikkTSpaceContext* pContext, const float fvTangent[],
                                    const float fSign, const int iFace, const int iVert)
    {
        MikkTSpaceHelper* self = me(pContext);
        unsigned int vIndex = self->_faceList[iFace * 3 + iVert];
        (*self->_tangents)[vIndex] = osg::Vec4(fvTangent[0], fvTangent[1], fvTangent[2], fSign);
    }
};

namespace osgVerse
{
    std::string getNodePathID(osg::Object& obj, osg::Node* root, char sep)
    {
        std::string pathID = obj.getName();
        osg::Node* parent = NULL;

#if OSG_VERSION_GREATER_THAN(3, 5, 9)
        osg::Drawable* d = obj.asDrawable();
#else
        osg::Drawable* d = dynamic_cast<osg::Drawable*>(&obj);
#endif
        if (d != NULL)
        {
            if (d->getNumParents() > 0) parent = d->getParent(0); if (!parent) return pathID;
            if (pathID.empty()) pathID = std::to_string(parent->asGeode()->getDrawableIndex(d));
        }
        else
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
            osg::Node* n = obj.asNode(); if (n == NULL) return pathID;
#else
            osg::Node* n = dynamic_cast<osg::Node*>(&obj); if (n == NULL) return pathID;
#endif
            if (n->getNumParents() > 0) parent = n->getParent(0); if (!parent) return pathID;
            if (pathID.empty()) pathID = std::to_string(parent->asGroup()->getChildIndex(n));
        }

        while (parent != NULL && parent != root)
        {
            osg::Node* current = parent; std::string currentID = current->getName();
            parent = (parent->getNumParents() > 0) ? parent->getParent(0) : NULL;
            if (parent != NULL && currentID.empty())
                currentID = std::to_string(parent->asGroup()->getChildIndex(current));
            if (currentID.empty()) currentID = "root";
            pathID = currentID + sep + pathID;
        }
        return pathID;
    }

    osg::Object* getFromPathID(const std::string& idData, osg::Object* root, char sep)
    {
        osgDB::StringList idList; osgDB::split(idData, idList, sep);
        if (root->getName() != idList[0] && idList[0] != "root") return NULL;

#if OSG_VERSION_GREATER_THAN(3, 3, 0)
        osg::Node* node = root ? root->asNode() : NULL;
#else
        osg::Node* node = dynamic_cast<osg::Node*>(root);
#endif
        if (node != NULL)
        {
            for (size_t i = 1; i < idList.size(); ++i)
            {
                const std::string& name = idList[i];
                osg::Group* parent = node ? node->asGroup() : NULL;
                if (parent == NULL)
                {
                    osg::Geode* parentG = node ? node->asGeode() : NULL;
                    if (parentG != NULL)
                    {
                        int index = atoi(name.c_str());
                        if (name == "0" && parentG->getNumDrawables() > 0)
                            return parentG->getDrawable(0);
                        else if (index > 0 && index < (int)parentG->getNumDrawables())
                            return parentG->getDrawable(index);
                        else
                        {
                            for (size_t j = 0; j < parentG->getNumDrawables(); ++j)
                            {
                                if (parentG->getDrawable(j)->getName() == name)
                                    return parentG->getDrawable(j);
                            }
                        }
                    }
                    return NULL;
                }

                node = NULL;
                if (name == "0")
                    { if (parent->getNumChildren() > 0) node = parent->getChild(0); }
                else
                {
                    int index = atoi(name.c_str());
                    if (index > 0 && index < (int)parent->getNumChildren())
                        node = parent->getChild(index);
                    else
                    {
                        for (size_t j = 0; j < parent->getNumChildren(); ++j)
                        {
                            if (parent->getChild(j)->getName() == name)
                            { node = parent->getChild(j); break; }
                        }
                    }
                }  // if (name == "0")
            }
            return node;
        }
        return root;
    }

    osg::Texture* generateNoises2D(int numCols, int numRows)
    {
        // RGBA rather than RGB: WebGPU (and therefore the WebGPU flavour of GLES) has no
        // three-channel float texture format, and an RGB32F image would be rejected there.
        // 16F rather than 32F: rgba32float is not filterable in WebGPU, so a texture bound to
        // an ordinary sampler2D is rejected as "UnfilterableFloat does not match Float".
        std::vector<osg::Vec4f> noises;
        for (int i = 0; i < numCols; ++i)
            for (int j = 0; j < numRows; ++j)
            {
                float angle = 2.0f * osg::PI * randomFloats(generator) / 8.0f;
                osg::Vec4 noise(cosf(angle), sinf(angle), randomFloats(generator), 1.0f);
                noises.push_back(noise);
            }

        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(numCols, numRows, 1, GL_RGBA, GL_FLOAT);
#ifdef VERSE_EMBEDDED_GLES2
        image->setInternalTextureFormat(GL_RGBA);
#else
        image->setInternalTextureFormat(GL_RGBA16F_ARB);
#endif
        memcpy(image->data(), (unsigned char*)&noises[0], image->getTotalSizeInBytes());

        osg::ref_ptr<osg::Texture2D> noiseTex = new osg::Texture2D;
        noiseTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
        noiseTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
        noiseTex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        noiseTex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        noiseTex->setImage(image.get());
        return noiseTex.release();
    }

    osg::Texture* generatePoissonDiscDistribution(int numSamples, int numRows)
    {
        // RGBA for the same reason as generateNoises2D(), 16F for the same reason too.
        std::vector<osg::Vec4f> distribution;
        for (int j = 0; j < numRows; ++j)
        {
            size_t attempts = 0; PoissonGenerator::DefaultPRNG prng;
            auto points = PoissonGenerator::GeneratePoissonPoints(numSamples * 2, prng);
            while (points.size() < numSamples && ++attempts < 100)
                points = PoissonGenerator::GeneratePoissonPoints(numSamples * 2, prng);

            for (int i = 0; i < numSamples; ++i)
                distribution.push_back(osg::Vec4(points[i].x, points[i].y, 0.0f, 1.0f));
        }

        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(numSamples, numRows, 1, GL_RGBA, GL_FLOAT);
#ifdef VERSE_EMBEDDED_GLES2
        image->setInternalTextureFormat(GL_RGBA);
#else
        image->setInternalTextureFormat(GL_RGBA16F_ARB);
#endif
        memcpy(image->data(), (unsigned char*)&distribution[0], image->getTotalSizeInBytes());

        osg::ref_ptr<osg::Texture> noiseTex = NULL;
        if (numRows > 1) noiseTex = new osg::Texture2D; else noiseTex = new osg::Texture1D;
        noiseTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
        noiseTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
        noiseTex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        noiseTex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        noiseTex->setImage(0, image.get());
        return noiseTex.release();
    }

    osg::Image* generateTransferFunction(int type, int resolution, int alpha)
    {
        osg::Vec4ub* values = new osg::Vec4ub[resolution];
        for (int i = 0; i < resolution; ++i)
        {
            float value = (float)i / (float)(resolution - 1);
            tinycolormap::Color c = tinycolormap::GetColor(value, (tinycolormap::ColormapType)type);
            values[i] = osg::Vec4ub((unsigned char)(c.r() * 255.0f), (unsigned char)(c.g() * 255.0f),
                                    (unsigned char)(c.b() * 255.0f), (unsigned char)alpha);
        }

        osg::ref_ptr<osg::Image> image1D = new osg::Image;
        image1D->setImage(resolution, 1, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
            (unsigned char*)values, osg::Image::USE_NEW_DELETE);
        return image1D.release();
    }

    osg::Image* generateHeatmapImage(const std::vector<osg::Vec2>& points, int width, int height,
                                     int radius, int type, int alpha)
    {
        if (width < 1 || height < 1) return NULL;
        heatmap_t* heatmap = heatmap_new((unsigned)width, (unsigned)height);
        heatmap_stamp_t* stamp = (radius > 0) ? heatmap_stamp_gen((unsigned)radius) : NULL;
        for (size_t i = 0; i < points.size(); ++i)
        {
            float u = std::max(0.0f, std::min(points[i].x(), 1.0f));
            float v = std::max(0.0f, std::min(points[i].y(), 1.0f));
            unsigned x = (unsigned)(u * (width - 1)), y = (unsigned)((1.0f - v) * (height - 1));
            if (stamp) heatmap_add_point_with_stamp(heatmap, x, y, stamp);
            else heatmap_add_point(heatmap, x, y);
        }

        // The first color is transparent so pixels without any point do not cover the background
        const int numColors = 64;
        std::vector<unsigned char> colors(numColors * 4);
        for (int i = 0; i < numColors; ++i)
        {
            tinycolormap::Color c = tinycolormap::GetColor(
                (float)i / (float)(numColors - 1), (tinycolormap::ColormapType)type);
            colors[i * 4 + 0] = (unsigned char)(c.r() * 255.0f);
            colors[i * 4 + 1] = (unsigned char)(c.g() * 255.0f);
            colors[i * 4 + 2] = (unsigned char)(c.b() * 255.0f);
            colors[i * 4 + 3] = (i == 0) ? 0 : (unsigned char)alpha;
        }

        heatmap_colorscheme_t* scheme = heatmap_colorscheme_load(colors.data(), numColors);
        unsigned char* pixels = heatmap_render_to(heatmap, scheme, NULL);
        osg::ref_ptr<osg::Image> image = new osg::Image;
        if (pixels)
            image->setImage(width, height, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                            pixels, osg::Image::USE_MALLOC_FREE);

        heatmap_colorscheme_free(scheme);
        if (stamp) heatmap_stamp_free(stamp);
        heatmap_free(heatmap);
        return image->data() ? image.release() : NULL;
    }

    LightmapParameters::LightmapParameters()
        : hemisphereSize(64), zNear(0.1f), zFar(1000.0f),
          clearColor(0.0f, 0.0f, 0.0f, 1.0f), interpolationPasses(2),
          interpolationThreshold(0.01f), distanceModifier(0.0f), width(512), height(512) {}

    struct LightmapBaker::Impl
    {
        int width, height;
#ifdef VERSE_USE_LIGHTMAPPER
        lm_context* context;
        bool geometrySet;
        std::vector<float> pixels;
        Impl() : width(0), height(0), context(NULL), geometrySet(false) {}
#else
        Impl() : width(0), height(0) {}
#endif
    };

    LightmapBaker::LightmapBaker(const LightmapParameters& param) : _impl(new Impl)
    {
        _impl->width = param.width; _impl->height = param.height;
#ifdef VERSE_USE_LIGHTMAPPER
        _impl->context = lmCreate(param.hemisphereSize, param.zNear, param.zFar,
                                  param.clearColor[0], param.clearColor[1], param.clearColor[2],
                                  param.interpolationPasses, param.interpolationThreshold,
                                  param.distanceModifier);
#endif
    }

    LightmapBaker::~LightmapBaker()
    {
#ifdef VERSE_USE_LIGHTMAPPER
        if (_impl->context) lmDestroy(_impl->context);
#endif
        delete _impl;
    }

    bool LightmapBaker::isValid() const
    {
#ifdef VERSE_USE_LIGHTMAPPER
        return _impl->context != NULL;
#else
        OSG_WARN << "[LightmapBaker] currently only work under Linux & GLCore\n";
        return false;
#endif
    }

    bool LightmapBaker::setGeometry(const osg::Vec3Array* positions, const osg::Vec3Array* normals,
                                    const osg::Vec2Array* lightmapUVs,
                                    const osg::DrawElements* indices)
    {
#ifdef VERSE_USE_LIGHTMAPPER
        if (!isValid() || !positions || positions->empty() || !lightmapUVs) return false;
        const int w = _impl->width, h = _impl->height;
        _impl->pixels.assign((size_t)w * h * 3, 0.0f);
        lmSetTargetLightmap(_impl->context, _impl->pixels.data(), w, h, 3);

        int count = (int)positions->size();
        lm_type indexType = LM_NONE; const void* indexPtr = NULL;
        if (indices)
        {
            if (dynamic_cast<const osg::DrawElementsUByte*>(indices)) indexType = LM_UNSIGNED_BYTE;
            else if (dynamic_cast<const osg::DrawElementsUShort*>(indices))
                indexType = LM_UNSIGNED_SHORT;
            else indexType = LM_UNSIGNED_INT;
            indexPtr = indices->getDataPointer();
            count = (int)indices->getNumIndices();
        }

        lmSetGeometry(_impl->context, NULL,
                      LM_FLOAT, positions->getDataPointer(), (int)sizeof(osg::Vec3),
                      normals ? LM_FLOAT : LM_NONE, normals ? normals->getDataPointer() : NULL,
                      (int)sizeof(osg::Vec3),
                      LM_FLOAT, lightmapUVs->getDataPointer(), (int)sizeof(osg::Vec2),
                      count, indexType, indexPtr);
        _impl->geometrySet = true;
        return true;
#else
        (void)positions; (void)normals; (void)lightmapUVs; (void)indices;
        return false;
#endif
    }

    bool LightmapBaker::begin(int viewport[4], osg::Matrixf& viewMatrix, osg::Matrixf& projMatrix)
    {
#ifdef VERSE_USE_LIGHTMAPPER
        if (!isValid() || !_impl->geometrySet) return false;
        float view[16], proj[16];
        if (!lmBegin(_impl->context, viewport, view, proj)) return false;
        std::memcpy(viewMatrix.ptr(), view, sizeof(float) * 16);
        std::memcpy(projMatrix.ptr(), proj, sizeof(float) * 16);
        return true;
#else
        (void)viewport; (void)viewMatrix; (void)projMatrix;
        return false;
#endif
    }

    void LightmapBaker::end()
    {
#ifdef VERSE_USE_LIGHTMAPPER
        if (isValid()) lmEnd(_impl->context);
#endif
    }

    float LightmapBaker::getProgress() const
    {
#ifdef VERSE_USE_LIGHTMAPPER
        return isValid() ? lmProgress(_impl->context) : 1.0f;
#else
        return 1.0f;
#endif
    }

    osg::Image* LightmapBaker::createImage()
    {
#ifdef VERSE_USE_LIGHTMAPPER
        if (!isValid() || _impl->pixels.empty()) return NULL;
        const size_t bytes = sizeof(float) * _impl->pixels.size();
        float* data = new float[_impl->pixels.size()];
        std::memcpy(data, _impl->pixels.data(), bytes);

        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->setImage(_impl->width, _impl->height, 1, GL_RGB32F_ARB, GL_RGB, GL_FLOAT,
                        (unsigned char*)data, osg::Image::USE_NEW_DELETE);
        return image.release();
#else
        return NULL;
#endif
    }

    void guessOpenGLVersions(int& contextVersion, int& glslVersion)
    {
#if defined(OSG_GL3_AVAILABLE)
        contextVersion = 300; glslVersion = 330;
#elif defined(OSG_GLES3_AVAILABLE)
        contextVersion = 300; glslVersion = 300;
#elif defined(OSG_GLES2_AVAILABLE)
        contextVersion = 100; glslVersion = 200;
#else
        contextVersion = 100; glslVersion = 130;
#endif
    }

    osg::Program* createDefaultProgram(const std::string& texSamplerName, Pipeline* pipeline)
    {
        std::string vertCode, fragCode;
        vertCode = std::string(
            "VERSE_VS_OUT vec4 uv, color;\n"
            "void main() {\n"
            "    uv = osg_MultiTexCoord0; color = osg_Color;\n"
            "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
            "}\n");

        if (texSamplerName.empty())
        {
            fragCode = std::string(
                "VERSE_FS_IN vec4 uv, color;\n"
                "VERSE_FS_OUT vec4 fragData;\n"
                "void main() {\n"
                "    fragData = color;\n"
                "    VERSE_FS_FINAL(fragData);\n"
                "}\n");
        }
        else
        {
            fragCode = std::string(
                "uniform sampler2D ") + texSamplerName + std::string(";\n"
                "VERSE_FS_IN vec4 uv, color;\n"
                "VERSE_FS_OUT vec4 fragData;\n"
                "void main() {\n"
                "    fragData = VERSE_TEX2D(") + texSamplerName + std::string(", uv.xy);\n"
                "    VERSE_FS_FINAL(fragData);\n"
                "}\n");
        }

        osg::Shader* vs = new osg::Shader(osg::Shader::VERTEX, vertCode);
        osg::Shader* fs = new osg::Shader(osg::Shader::FRAGMENT, fragCode);
        if (pipeline)
        {
            pipeline->createShaderDefinitionsFromPipeline(vs);
            pipeline->createShaderDefinitionsFromPipeline(fs);
        }
        else
        {
            int cxtVer = 0, glslVer = 0; guessOpenGLVersions(cxtVer, glslVer);
            Pipeline::createShaderDefinitions(vs, cxtVer, glslVer);
            Pipeline::createShaderDefinitions(fs, cxtVer, glslVer);
        }

        osg::ref_ptr<osg::Program> prog = new osg::Program;
        vs->setName("Unlit_VS"); prog->addShader(vs); fs->setName("Unlit_FS"); prog->addShader(fs);
        prog->setName("DEFAULT_PROGRAM"); return prog.release();
    }

    osg::Texture2D* createDefaultTexture(const osg::Vec4& color)
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_RGBA);

        osg::Vec4ub* ptr = (osg::Vec4ub*)image->data();
        *ptr = osg::Vec4ub(color[0] * 255, color[1] * 255, color[2] * 255, color[3] * 255);

        osg::ref_ptr<osg::Texture2D> tex2D = new osg::Texture2D;
        tex2D->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        tex2D->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        tex2D->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::REPEAT);
        tex2D->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::REPEAT);
        tex2D->setImage(image.get()); return tex2D.release();
    }

    osg::Texture2DArray* createDefaultTextureArray(const osg::Vec4& color, int layers)
    {
        osg::ref_ptr<osg::Texture2DArray> texArray = new osg::Texture2DArray;
        texArray->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
        texArray->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
        texArray->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        texArray->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
        for (int i = 0; i < layers; ++i)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
            image->setInternalTextureFormat(GL_RGBA);

            osg::Vec4ub* ptr = (osg::Vec4ub*)image->data();
            *ptr = osg::Vec4ub(color[0] * 255, color[1] * 255, color[2] * 255, color[3] * 255);
            texArray->setImage(i, image.get());
        }
        return texArray.release();
    }

    osg::Texture2D* createTexture2D(osg::Image* image, osg::Texture::WrapMode mode)
    {
        osg::ref_ptr<osg::Texture2D> tex2D = new osg::Texture2D;
        tex2D->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR_MIPMAP_LINEAR);
        tex2D->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
        tex2D->setWrap(osg::Texture2D::WRAP_S, mode);
        tex2D->setWrap(osg::Texture2D::WRAP_T, mode);
        tex2D->setResizeNonPowerOfTwoHint(false);
        tex2D->setImage(image); return tex2D.release();
    }

    void applyTextureAttributeAndModes(osg::StateSet* ss, int unit, osg::Texture* tex, int values)
    {
        if (ss == NULL || tex == NULL) return;
        osg::StateAttribute::GLModeValue v = (osg::StateAttribute::GLModeValue)values;
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
        // No glEnable(tex_mode) in GLES 2.0/3.x and GL3/4: the mode does not exist there and the
        // driver would report an invalid enum for every draw using the state set
        ss->setTextureAttribute(unit, tex, v);
#else
        // A buffer texture is sampled from the shader only and has no fixed-function enable:
        // GL_TEXTURE_BUFFER is not a valid capability, so it is set without its mode even here,
        // where the other textures still need the mode for the fixed-function pipeline to sample
        // them (a compatibility profile context reaches this path too)
        if (dynamic_cast<osg::TextureBuffer*>(tex) != NULL) ss->setTextureAttribute(unit, tex, v);
        else ss->setTextureAttributeAndModes(unit, tex, v);
#endif
    }

    bool promoteIndicesTo16Bit(osg::Geometry* geom)
    {
        bool changed = false;
        if (geom == NULL) return changed;
        for (unsigned int i = 0; i < geom->getNumPrimitiveSets(); ++i)
        {
            const osg::DrawElementsUByte* oldElems =
                dynamic_cast<const osg::DrawElementsUByte*>(geom->getPrimitiveSet(i));
            if (oldElems == NULL) continue;
            osg::ref_ptr<osg::DrawElementsUShort> elems = new osg::DrawElementsUShort(
                oldElems->getMode(), oldElems->begin(), oldElems->end());
            geom->setPrimitiveSet(i, elems.get());
            changed = true;
        }
        return changed;
    }

    osg::Geode* createScreenQuad(const osg::Vec3& corner, float width, float height, const osg::Vec4& uvRange)
    {
        osg::Geometry* geom = osg::createTexturedQuadGeometry(
            corner, osg::Vec3(width, 0.0f, 0.0f), osg::Vec3(0.0f, height, 0.0f),
            uvRange[0], uvRange[1], uvRange[2], uvRange[3]);
        geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
        promoteIndicesTo16Bit(geom);  // see the note above: avoids a per-draw readback on WebGPU

        osg::ref_ptr<osg::Geode> quad = new osg::Geode;
        quad->addDrawable(geom);

        int values = osg::StateAttribute::OFF | osg::StateAttribute::PROTECTED;
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
        quad->getOrCreateStateSet()->setAttribute(
            new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::FILL), values);
        quad->getOrCreateStateSet()->setMode(GL_LIGHTING, values);
#endif
        return quad.release();
    }

    osg::Camera* createRTTCamera(osg::Camera::BufferComponent buffer, osg::Image* image,
                                 osg::Node* child, osg::GraphicsContext* gc)
    {
        osg::ref_ptr<osg::Camera> camera = new osg::Camera;
        camera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        camera->setClearMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        camera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        camera->setRenderOrder(osg::Camera::PRE_RENDER);
        if (gc) camera->setGraphicsContext(gc);
        if (child) camera->addChild(child);

        if (image)
        {
            camera->setViewport(0, 0, image->s(), image->t());
            camera->attach(buffer, image);
        }
        return camera.release();
    }

    osg::Camera* createRTTCamera(osg::Camera::BufferComponent buffer, osg::Texture* tex,
                                 osg::GraphicsContext* gc, bool screenSpaced)
    {
        osg::ref_ptr<osg::Camera> camera = new osg::Camera;
        camera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        camera->setClearMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        camera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        camera->setRenderOrder(osg::Camera::PRE_RENDER);
        if (gc) camera->setGraphicsContext(gc);
        if (tex)
        {
            tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
            tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
            camera->setViewport(0, 0, tex->getTextureWidth(), tex->getTextureHeight());
            camera->attach(buffer, tex);
        }

        if (screenSpaced)
        {
            camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
            camera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
            camera->setViewMatrix(osg::Matrix::identity());
            camera->addChild(createScreenQuad(osg::Vec3(), 1.0f, 1.0f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f)));
        }
        return camera.release();
    }

    osg::Group* createRTTCube(osg::Camera::BufferComponent buffer, osg::TextureCubeMap* tex,
                              osg::Node* child, osg::GraphicsContext* gc)
    {
        osg::ref_ptr<osg::Group> cameraRoot = new osg::Group;
        for (int i = 0; i < 6; ++i)
        {
            osg::ref_ptr<osg::Camera> camera = new osg::Camera;
            camera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
            camera->setClearMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            camera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
            camera->setRenderOrder(osg::Camera::PRE_RENDER);
            camera->setReferenceFrame(osg::Transform::RELATIVE_RF);
            if (gc) camera->setGraphicsContext(gc);
            if (child) camera->addChild(child);
            cameraRoot->addChild(camera.get());

            if (tex)
            {
                tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
                tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
                camera->setViewport(0, 0, tex->getTextureWidth(), tex->getTextureHeight());
                camera->attach(buffer, tex, 0, i);
            }

            switch ((osg::TextureCubeMap::Face)i)
            {
            case osg::TextureCubeMap::POSITIVE_X:
                camera->setViewMatrix(osg::Matrix::rotate(-osg::PI_2, osg::Z_AXIS));
                camera->setName("POSITIVE_X"); break;
            case osg::TextureCubeMap::NEGATIVE_X:
                camera->setViewMatrix(osg::Matrix::rotate(osg::PI_2, osg::Z_AXIS));
                camera->setName("NEGATIVE_X"); break;
            case osg::TextureCubeMap::POSITIVE_Y:
                camera->setViewMatrix(osg::Matrix::rotate(-osg::PI_2, osg::X_AXIS));
                camera->setName("POSITIVE_Y"); break;
            case osg::TextureCubeMap::NEGATIVE_Y:
                camera->setViewMatrix(osg::Matrix::rotate(osg::PI_2, osg::X_AXIS));
                camera->setName("NEGATIVE_Y"); break;
            case osg::TextureCubeMap::POSITIVE_Z:
                camera->setViewMatrix(osg::Matrix::identity());
                camera->setName("POSITIVE_Z"); break;
            case osg::TextureCubeMap::NEGATIVE_Z:
                camera->setViewMatrix(osg::Matrix::rotate(osg::PI, osg::Z_AXIS));
                camera->setName("NEGATIVE_Z"); break;
            default: break;
            }
        }
        return cameraRoot.release();
    }

    osg::Camera* createHUDCamera(osg::GraphicsContext* gc, int w, int h)
    {
        osg::ref_ptr<osg::Camera> camera = new osg::Camera;
        camera->setClearMask(GL_DEPTH_BUFFER_BIT);
        camera->setRenderOrder(osg::Camera::POST_RENDER);
        camera->setAllowEventFocus(false);
        if (gc) camera->setGraphicsContext(gc);

        camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        camera->setViewport(0, 0, w, h);
        camera->setProjectionMatrix(osg::Matrix::ortho(0.0, w, 0.0, h, -1.0, 1.0));
        camera->setViewMatrix(osg::Matrix::identity());
        camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
        camera->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
#endif
        return camera.release();
    }

    osg::Camera* createHUDCamera(osg::GraphicsContext* gc, int w, int h, const osg::Vec3& quadPt,
                                 float quadW, float quadH, const osg::Vec4& texcoord, bool screenSpaced, bool clearColor)
    {
        osg::ref_ptr<osg::Camera> camera = new osg::Camera;
        camera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        camera->setClearMask(clearColor ? (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT) : GL_DEPTH_BUFFER_BIT);
        camera->setRenderOrder(osg::Camera::POST_RENDER);
        camera->setAllowEventFocus(false);
        if (gc) camera->setGraphicsContext(gc);
        camera->setViewport(0, 0, w, h);
        camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
        camera->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
#endif

        if (screenSpaced)
        {
            camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
            camera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
            camera->setViewMatrix(osg::Matrix::identity());
            if (quadW > 0.0f && quadH > 0.0f)
                camera->addChild(createScreenQuad(quadPt, quadW, quadH, texcoord));
        }
        return camera.release();
    }

    void alignCameraToBox(osg::Camera* camera, const VERSE_BOUNDINGBOX_TYPE& bb,
                          int resW, int resH, osg::TextureCubeMap::Face face)
    {
        double xHalf = (bb.xMax() - bb.xMin()) / 2.0, yHalf = (bb.yMax() - bb.yMin()) / 2.0;
        double zHalf = (bb.zMax() - bb.zMin()) / 2.0, h0 = 0.0, h1 = 0.0, hD = 0.0;
        osg::Vec3 dir = osg::Z_AXIS, up = osg::Y_AXIS;
        switch (face)
        {
        case osg::TextureCubeMap::POSITIVE_X:
            h0 = yHalf; h1 = zHalf; hD = xHalf; dir = osg::X_AXIS; up = osg::Z_AXIS; break;
        case osg::TextureCubeMap::NEGATIVE_X:
            h0 = yHalf; h1 = zHalf; hD = xHalf; dir = -osg::X_AXIS; up = osg::Z_AXIS; break;
        case osg::TextureCubeMap::POSITIVE_Y:
            h0 = xHalf; h1 = zHalf; hD = yHalf; dir = osg::Y_AXIS; up = osg::Z_AXIS; break;
        case osg::TextureCubeMap::NEGATIVE_Y:
            h0 = xHalf; h1 = zHalf; hD = yHalf; dir = -osg::Y_AXIS; up = osg::Z_AXIS; break;
        case osg::TextureCubeMap::NEGATIVE_Z:
            h0 = xHalf; h1 = yHalf; hD = zHalf; dir = -osg::Z_AXIS; break;
        default:  // POSITIVE_Z
            h0 = xHalf; h1 = yHalf; hD = zHalf; break;
        }

        double halfResW = (float)(resW / 2) - 0.5, halfResH = (float)(resH / 2) - 0.5;
        double halfPW = (h0 / halfResW) * 0.5, halfPH = (h1 / halfResH) * 0.5;
        camera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        camera->setViewMatrixAsLookAt(bb.center() + dir * hD, bb.center(), up);
        camera->setProjectionMatrixAsOrtho(
            -h0 - halfPW, h0 + halfPW, -h1 - halfPH, h1 + halfPH, 0.0, hD * 2.05);
        camera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    }

    std::vector<OrbitView> createOrbitViews(const osg::BoundingSphere& bs, float stepDegrees,
                                            float horizontalStart, float horizontalRange,
                                            float verticalStart, float verticalRange,
                                            float fov, float aspect, float distanceScale)
    {
        std::vector<OrbitView> views;
        if (stepDegrees < 0.01f) stepDegrees = 30.0f;
        if (horizontalRange <= 0.0f) horizontalRange = 360.0f;
        if (verticalRange <= 0.0f) verticalRange = 0.01f;
        if (aspect <= 0.0f) aspect = 1.0f;
        if (fov < 1.0f) fov = 60.0f; else if (fov > 170.0f) fov = 170.0f;
        if (distanceScale < 1.0f) distanceScale = 1.0f;

        // Compute the orbit distance so that the whole bounding sphere is inside the frustum
        float radius = bs.radius(); if (radius < 1e-4f) radius = 1e-4f;
        float vFov = osg::DegreesToRadians(fov);
        float hFov = 2.0f * atanf(tanf(vFov * 0.5f) * aspect);
        float distance = radius / sinf(std::min(vFov, hFov) * 0.5f) * distanceScale;
        double nearPlane = std::max((double)distance * 0.001, 0.01);
        double farPlane = (double)distance + (double)radius * 2.0;
        const osg::Vec3& center = bs.center();

        // A closed 360-degrees range should not generate the start angle twice
        unsigned int hCount = (unsigned int)(horizontalRange / stepDegrees + 0.5f);
        if (hCount == 0) hCount = 1;
        unsigned int hTotal = (horizontalRange >= 359.99f) ? hCount : hCount + 1;

        unsigned int vCount = (unsigned int)(verticalRange / stepDegrees + 0.5f);
        unsigned int vTotal = vCount + 1;

        for (unsigned int vi = 0; vi < vTotal; ++vi)
        {
            float elevation = verticalStart + (float)vi * stepDegrees;
            if (elevation < -90.0f) elevation = -90.0f; else if (elevation > 90.0f) elevation = 90.0f;
            bool atPole = (fabsf(elevation) > 89.99f);

            unsigned int numViews = atPole ? 1 : hTotal;
            for (unsigned int hi = 0; hi < numViews; ++hi)
            {
                float azimuth = (atPole || numViews == 1) ? horizontalStart
                                                          : horizontalStart + (float)hi * stepDegrees;
                float a = osg::DegreesToRadians(azimuth);
                float e = osg::DegreesToRadians(elevation);
                osg::Vec3 dir(cosf(e) * cosf(a), cosf(e) * sinf(a), sinf(e));

                OrbitView view;
                view.azimuth = azimuth; view.elevation = elevation;
                view.center = center;
                view.eye = center + dir * distance;
                view.up = (fabsf(dir.z()) > 0.999f) ? osg::Vec3(0.0f, 1.0f, 0.0f) : osg::Vec3(0.0f, 0.0f, 1.0f);
                view.view = osg::Matrix::lookAt(view.eye, view.center, view.up);
                view.proj = osg::Matrix::perspective(fov, aspect, nearPlane, farPlane);
                views.push_back(view);
            }
        }
        return views;
    }

    osg::HeightField* createHeightField(osg::Node* node, int resX, int resY, osg::View* userViewer)
    {
        osg::ComputeBoundsVisitor cbv; node->accept(cbv);
        osg::BoundingBox bbox = cbv.getBoundingBox();
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(resX, resY, 1, GL_LUMINANCE, GL_FLOAT);
        image->setInternalTextureFormat(GL_LUMINANCE32F_ARB);

        osg::ref_ptr<osg::Camera> camera = createImageCamera(image.get(), bbox); camera->addChild(node);
        osg::ref_ptr<osgViewer::Viewer> viewer = dynamic_cast<osgViewer::Viewer*>(userViewer);
        {
            const char* vsCode = {
                "VERSE_VS_OUT float depth;\n"
                "void main() {\n"
                "    depth = -(VERSE_MATRIX_MV * osg_Vertex).z;\n"
                "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
                "}\n"
            };
            const char* fsCode = {
                "VERSE_FS_IN float depth;\n"
                "VERSE_FS_OUT vec4 fragData;\n"
                "void main() {\n"
                "    fragData = vec4(depth, 1.0, 1.0, 1.0);\n"
                "    VERSE_FS_FINAL(fragData);\n"
                "}\n"
            };
            APPLY_PROGRAM(camera->getOrCreateStateSet(), vsCode, fsCode);
            advanceImageViewer(viewer.get(), camera.get(), image.get(), true);
        }

        osg::ref_ptr<osg::HeightField> hf = new osg::HeightField;
        hf->allocate(resX, resY); hf->setOrigin(bbox._min);
        hf->setXInterval((bbox.xMax() - bbox.xMin()) / (float)(resX - 1));
        hf->setYInterval((bbox.yMax() - bbox.yMin()) / (float)(resY - 1));

        float* ptr = (float*)image->data(); float zRange = bbox.zMax() - bbox.zMin();
        for (int y = 0; y < resY; ++y) for (int x = 0; x < resX; ++x)
        {
            float eyeZ = *(ptr + (y * resX) + x);
            if (eyeZ <= 0.0f) hf->setHeight(x, y, 0.0f);
            else hf->setHeight(x, y, zRange - eyeZ);
        }
        return hf.release();
    }

    osg::Image* createSnapshot(osg::Node* node, int resX, int resY, osg::View* userViewer)
    {
        osg::ComputeBoundsVisitor cbv; node->accept(cbv);
        osg::BoundingBox bbox = cbv.getBoundingBox();
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(resX, resY, 1, GL_RGB, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_RGB8);

        osg::ref_ptr<osg::Camera> camera = createImageCamera(image.get(), bbox); camera->addChild(node);
        osg::ref_ptr<osgViewer::Viewer> viewer = dynamic_cast<osgViewer::Viewer*>(userViewer);
        {
            const char* vsCode = {
                "VERSE_VS_OUT vec2 uv;\n"
                "void main() {\n"
                "    uv = osg_MultiTexCoord0.st;\n"
                "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
                "}\n"
            };
            const char* fsCode = {
                "uniform sampler2D BaseTexture;\n"
                "VERSE_FS_IN vec2 uv;\n"
                "VERSE_FS_OUT vec4 fragData;\n"
                "void main() {\n"
                "    fragData = VERSE_TEX2D(BaseTexture, uv);\n"
                "    VERSE_FS_FINAL(fragData);\n"
                "}\n"
            };
            APPLY_PROGRAM(camera->getOrCreateStateSet(), vsCode, fsCode);
            osgVerse::applyTextureAttributeAndModes(
                camera->getOrCreateStateSet(), 0, createDefaultTexture(osg::Vec4(0.8f, 0.8f, 0.8f, 1.0f)));
            camera->getOrCreateStateSet()->addUniform(new osg::Uniform("BaseTexture", (int)0));
            advanceImageViewer(viewer.get(), camera.get(), image.get(), true);
        }
        camera = NULL; viewer = NULL; return image.release();
    }

    osg::Image* createShadingResult(osg::StateSet& ss, int resX, int resY, osg::View* userViewer)
    {
        osg::ref_ptr<osg::Geode> node = createScreenQuad(
            osg::Vec3(), 1.0f, 1.0f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        osg::ComputeBoundsVisitor cbv; node->accept(cbv);
        osg::BoundingBox bbox = cbv.getBoundingBox();
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(resX, resY, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_RGBA8);

        osg::ref_ptr<osg::Camera> camera = createImageCamera(image.get(), bbox);
        osg::ref_ptr<osgViewer::Viewer> viewer = dynamic_cast<osgViewer::Viewer*>(userViewer);
        {
            camera->addChild(node); node->setStateSet(new osg::StateSet(ss));
            advanceImageViewer(viewer.get(), camera.get(), image.get(), false);
        }
        camera = NULL; viewer = NULL; return image.release();
    }

    osg::Image* createInterpolatedMap(const std::vector<osg::Vec2>& points, const std::vector<osg::Vec4>& values,
                                      int resX, int resY, int valueComponents, bool toInt8, osg::View* userViewer)
    {
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(points.size());
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(values.size());
        for (size_t i = 0; i < va->size(); ++i) { (*va)[i] = osg::Vec3(points[i], 0.0f); (*ca)[i] = values[i]; }

        osg::ref_ptr<osgUtil::DelaunayTriangulator> dt = new osgUtil::DelaunayTriangulator(va.get());
        if (!dt->triangulate() || points.size() != values.size()) return NULL;
        osg::ref_ptr<osg::Geometry> geom = createGeometry(
            va.get(), dt->getOutputNormalArray(), osg::Vec4(), dt->getTriangles());
        geom->setColorArray(ca.get()); geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);

        osg::ref_ptr<osg::Geode> geode = new osg::Geode; geode->addDrawable(geom.get());
        osg::ComputeBoundsVisitor cbv; geode->accept(cbv);
        osg::BoundingBox bbox = cbv.getBoundingBox();
        osg::ref_ptr<osg::Image> image = new osg::Image;
        switch (valueComponents)
        {
        case 1:
            image->allocateImage(resX, resY, 1, GL_LUMINANCE, toInt8 ? GL_UNSIGNED_BYTE : GL_FLOAT);
            image->setInternalTextureFormat(toInt8 ? GL_LUMINANCE8 : GL_LUMINANCE32F_ARB); break;
        case 2:
            image->allocateImage(resX, resY, 1, GL_RG, toInt8 ? GL_UNSIGNED_BYTE : GL_FLOAT);
            image->setInternalTextureFormat(toInt8 ? GL_RG8 : GL_RG32F); break;
        case 3:
            image->allocateImage(resX, resY, 1, GL_RGB, toInt8 ? GL_UNSIGNED_BYTE : GL_FLOAT);
            image->setInternalTextureFormat(toInt8 ? GL_RGB8 : GL_RGB32F_ARB); break;
        default:
            image->allocateImage(resX, resY, 1, GL_RGBA, toInt8 ? GL_UNSIGNED_BYTE : GL_FLOAT);
            image->setInternalTextureFormat(toInt8 ? GL_RGBA8 : GL_RGBA32F_ARB); break;
        }

        osg::ref_ptr<osg::Camera> camera = createImageCamera(image.get(), bbox); camera->addChild(geode.get());
        osg::ref_ptr<osgViewer::Viewer> viewer = dynamic_cast<osgViewer::Viewer*>(userViewer);
        {
            const char* vsCode = {
                "VERSE_VS_OUT vec4 color;\n"
                "void main() {\n"
                "    color = osg_Color;\n"
                "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
                "}\n"
            };
            const char* fsCode = {
                "VERSE_FS_IN vec4 color;\n"
                "VERSE_FS_OUT vec4 fragData;\n"
                "void main() {\n"
                "    fragData = color;\n"
                "    VERSE_FS_FINAL(fragData);\n"
                "}\n"
            };
            APPLY_PROGRAM(camera->getOrCreateStateSet(), vsCode, fsCode);
            advanceImageViewer(viewer.get(), camera.get(), image.get(), false);
        }
        camera = NULL; viewer = NULL; return image.release();
    }

    TangentSpaceVisitor::TangentSpaceVisitor(const float threshold)
    :   osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
        _angularThreshold(threshold), _numThreads(0)
    {}

    TangentSpaceVisitor::~TangentSpaceVisitor()
    {
        flush();
    }

    void TangentSpaceVisitor::flush()
    {
        if (_geometries.empty()) return;

        int numThreads = _numThreads;
        if (numThreads <= 0)
        {
            numThreads = (int)std::thread::hardware_concurrency();
            if (numThreads <= 0) numThreads = 1;
        }

        const size_t numGeometries = _geometries.size();
        std::vector<osg::Geometry*> geomList(numGeometries);
        std::vector<osg::ref_ptr<osg::Vec4Array>> tangentList(numGeometries);
        for (size_t i = 0; i < numGeometries; ++i) geomList[i] = _geometries[i].get();

#if defined(_OPENMP)
        omp_set_num_threads(numThreads);
#endif

        // Geometries are independent from each other, so they can be processed simultaneously
#pragma omp parallel for schedule(dynamic) if(numThreads > 1 && numGeometries > 1)
        for (long i = 0; i < (long)numGeometries; ++i)
        {
            osg::Geometry* geom = geomList[i];
            osg::TriangleIndexFunctor<MikkTSpaceHelper> functor;
            geom->accept(functor);
            if (!functor.initialize(geom)) continue;

            if (functor._hasSharedVertices)
            {
                if (!functor.shouldUseMikkTSpace())
                {
                    functor.generateAccumulatedTangents();
                    tangentList[i] = functor._tangents;
                }
                else if (functor.generateMikktSpace(_angularThreshold))
                    tangentList[i] = functor._tangents;
                if (!tangentList[i].valid())
                {
                    functor.generateAccumulatedTangents();
                    tangentList[i] = functor._tangents;
                }
            }
            else
            {
                functor.generateFastTangents();
                tangentList[i] = functor._tangents;
            }
        }

        // Adding the arrays to geometries must be done on a single thread, as dirtyBound()
        // may be propagated to shared parents and is not thread-safe
        for (size_t i = 0; i < numGeometries; ++i)
        {
            if (!tangentList[i].valid()) continue;
            _geometries[i]->setVertexAttribArray(6, tangentList[i].get());
            _geometries[i]->setVertexAttribBinding(6, osg::Geometry::BIND_PER_VERTEX);
        }
        _geometries.clear();
    }

    void TangentSpaceVisitor::apply(osg::Geode& node)
    {
#if OSG_VERSION_LESS_OR_EQUAL(3, 4, 1)
        for (unsigned int i = 0; i < node.getNumDrawables(); ++i)
        {
            osg::Geometry* geom = node.getDrawable(i)->asGeometry();
            if (geom) apply(*geom);
        }
#endif
        traverse(node);
    }

    void TangentSpaceVisitor::apply(osg::Geometry& geom)
    {
#if OSG_VERSION_GREATER_THAN(3, 4, 1)
        if (geom.getNormalArray() == NULL) { traverse(geom); return; }
        if (geom.getNormalBinding() != osg::Geometry::BIND_PER_VERTEX) { traverse(geom); return; }

        if (geom.getVertexAttribArray(6) != NULL &&
            geom.getVertexAttribBinding(6) == osg::Geometry::BIND_PER_VERTEX)
        { traverse(geom); return; }  // already set
#else
        if (geom.getNormalArray() == NULL) return;
        if (geom.getNormalBinding() != osg::Geometry::BIND_PER_VERTEX) return;

        if (geom.getVertexAttribArray(6) != NULL &&
            geom.getVertexAttribBinding(6) == osg::Geometry::BIND_PER_VERTEX) return;
#endif

        _geometries.push_back(&geom);
#if OSG_VERSION_GREATER_THAN(3, 4, 1)
        traverse(geom);
#endif
    }

    NormalMapGenerator::NormalMapGenerator(double nStrength, double spScale, double spContrast, bool nInvert)
    :   osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
        _nStrength(nStrength), _spScale(spScale), _spContrast(spContrast),
        _normalMapUnit(1), _specMapUnit(2), _nInvert(nInvert) {}

    void NormalMapGenerator::apply(osg::Node& node)
    {
        if (node.getStateSet()) apply(*node.getStateSet());
        traverse(node);
    }

    void NormalMapGenerator::apply(osg::Geode& node)
    {
#if OSG_VERSION_LESS_OR_EQUAL(3, 4, 1)
        for (unsigned int i = 0; i < node.getNumDrawables(); ++i)
        {
            osg::Drawable* drawable = node.getDrawable(i);
            if (drawable) apply(*drawable);
        }
#endif
        if (node.getStateSet()) apply(*node.getStateSet());
        traverse(node);
    }

    void NormalMapGenerator::apply(osg::Drawable& drawable)
    {
        if (drawable.getStateSet()) apply(*drawable.getStateSet());
#if OSG_VERSION_GREATER_THAN(3, 4, 1)
        traverse(drawable);
#endif
    }

    void NormalMapGenerator::apply(osg::StateSet& ss)
    {
        osg::Texture2D* tex2D = dynamic_cast<osg::Texture2D*>(
            ss.getTextureAttribute(0, osg::StateAttribute::TEXTURE));
        if (!tex2D) return;

        osg::Image* image = tex2D->getImage();
        if (!image || (image && !image->valid())) return;
        if ((image->getPixelFormat() != GL_RGBA && image->getPixelFormat() != GL_RGB) ||
            image->getDataType() != GL_UNSIGNED_BYTE)
        {
            OSG_NOTICE << "[NormalMapGenerator] Only support Vec3ub/Vec4ub pixels, mismatched with "
                       << image->getFileName() << std::endl; return;
        }

        double invPixel = 1.0 / 255.0;
        std::string fileName = osgDB::getSimpleFileName(image->getFileName());
        if (_normalMapUnit > 0)
        {
            osg::ref_ptr<osg::Image> nMap;
            std::string normFile = _cacheFolder + "/" + fileName + ".norm.png";
            if (!_cacheFolder.empty())
            {
                if (osgDB::fileExists(normFile))
                    nMap = osgDB::readImageFile(normFile);
            }

            if (!nMap)
            {
                NormalmapGenerator ng(IntensityMap::AVERAGE, invPixel, invPixel, invPixel, invPixel);
                nMap = ng.calculateNormalmap(image, NormalmapGenerator::PREWITT, _nStrength, _nInvert);
                if (!_cacheFolder.empty()) osgDB::writeImageFile(*nMap, normFile);
            }

            if (nMap.valid() && nMap->valid())
                osgVerse::applyTextureAttributeAndModes(&ss, _normalMapUnit, createTexture2D(nMap.get()));
        }

        if (_specMapUnit > 0)
        {
            osg::ref_ptr<osg::Image> spMap;
            std::string specFile = _cacheFolder + "/" + fileName + ".spec.png";
            if (!_cacheFolder.empty())
            {
                if (osgDB::fileExists(specFile))
                    spMap = osgDB::readImageFile(specFile);
            }

            if (!spMap)
            {
                SpecularmapGenerator spg(IntensityMap::AVERAGE, invPixel, invPixel, invPixel, invPixel);
                spMap = spg.calculateSpecmap(image, _spScale, _spContrast);
                if (!_cacheFolder.empty()) osgDB::writeImageFile(*spMap, specFile);
            }

            if (spMap.valid() && spMap->valid())
                osgVerse::applyTextureAttributeAndModes(&ss, _specMapUnit, createTexture2D(spMap.get()));
        }
        OSG_NOTICE << "Normal-map generation for " << fileName << " finished" << std::endl;
    }

    float ActiveNodeVisitor::getDistanceToEyePoint(const osg::Vec3& pos, bool useLODScale) const
    {
        if (useLODScale) return (pos - getEyeLocal()).length() * getLODScale();
        else return (pos - getEyeLocal()).length();
    }

    float ActiveNodeVisitor::getDistanceFromEyePoint(const osg::Vec3& pos, bool useLODScale) const
    {
        if (useLODScale) return (pos - getViewPointLocal()).length() * getLODScale();
        else return (pos - getViewPointLocal()).length();
    }

    float ActiveNodeVisitor::getDistanceToViewPoint(const osg::Vec3& pos, bool useLODScale) const
    {
        const osg::Matrix& matrix = *_modelviewStack.back();
        float dist = -(pos[0] * matrix(0, 2) + pos[1] * matrix(1, 2) + pos[2] * matrix(2, 2) + matrix(3, 2));
        if (useLODScale) return dist * getLODScale(); else return dist;
    }

    void ActiveNodeVisitor::setViewParameters(const osg::Matrix& mvMat, const osg::Matrix& projMat,
                                              osg::Viewport* vp, int refFrame, int refOrder, bool toReset)
    {
        if (toReset) osg::CullStack::reset();
        if (vp) pushViewport(vp);

        osg::RefMatrix* projection = 0;
        osg::RefMatrix* modelview = 0;
        if (refFrame == osg::Transform::RELATIVE_RF)
        {
            if (refOrder == osg::Camera::POST_MULTIPLY)
            {
                projection = createOrReuseMatrix(*getProjectionMatrix() * projMat);
                modelview = createOrReuseMatrix(*getModelViewMatrix() * mvMat);
            }
            else   // pre multiply
            {
                projection = createOrReuseMatrix(projMat * (*getProjectionMatrix()));
                modelview = createOrReuseMatrix(mvMat * (*getModelViewMatrix()));
            }
        }
        else
        {
            projection = createOrReuseMatrix(projMat);
            modelview = createOrReuseMatrix(mvMat);
        }
        pushProjectionMatrix(projection);
        pushModelViewMatrix(modelview, (osg::Transform::ReferenceFrame)refFrame);
    }

    void ActiveNodeVisitor::apply(osg::Camera& node)
    {
        setViewParameters(node.getViewMatrix(), node.getProjectionMatrix(), node.getViewport(),
                          node.getReferenceFrame(), node.getTransformOrder(), false);
        traverse(node);
        if (node.getViewport()) popViewport();
    }

    void Frustum::create(const osg::Matrix& modelview, const osg::Matrix& originProj,
                         double preferredNear, double preferredFar)
    {
        double znear = 0.0, zfar = 0.0, epsilon = 1e-6;
        osg::Matrixd proj = originProj;
        if (preferredNear < preferredFar)
        {
            double zdiff = preferredFar - preferredNear;
            if (fabs(proj(0, 3)) < epsilon  && fabs(proj(1, 3)) < epsilon  && fabs(proj(2, 3)) < epsilon)
            {
                double left = 0.0, right = 0.0, bottom = 0.0, top = 0.0;
                proj.getOrtho(left, right, bottom, top, znear, zfar);
                if (preferredNear >= 0.0f) znear = preferredNear;
                proj = osg::Matrix::ortho(left, right, bottom, top, znear, znear + zdiff);
            }
            else
            {
                double ratio = 0.0, fovy = 0.0;
                proj.getPerspective(fovy, ratio, znear, zfar);
                if (preferredNear >= 0.0f) znear = preferredNear;
                proj = osg::Matrix::perspective(fovy, ratio, znear, znear + zdiff);
            }
        }

        osg::Matrixd clipToWorld;
        clipToWorld.invert(modelview * proj);
        corners[0].set(-1.0, -1.0, -1.0); corners[1].set(1.0, -1.0, -1.0);
        corners[2].set(1.0, 1.0, -1.0); corners[3].set(-1.0, 1.0, -1.0);
        corners[4].set(-1.0, -1.0, 1.0); corners[5].set(1.0, -1.0, 1.0);
        corners[6].set(1.0, 1.0, 1.0); corners[7].set(-1.0, 1.0, 1.0);
        for (int i = 0; i < 8; ++i) corners[i] = corners[i] * clipToWorld;

        centerNearPlane = (corners[0] + corners[1] + corners[2] + corners[3]) * 0.25;
        centerFarPlane = (corners[4] + corners[5] + corners[6] + corners[7]) * 0.25;
        center = (centerNearPlane + centerFarPlane) * 0.5;
        frustumDir = centerFarPlane - centerNearPlane;
        frustumDir.normalize();
    }

    Frustum::AABB Frustum::createShadowBound(
            const std::vector<osg::Vec3d>& refPoints, const osg::Matrix& worldToLocal)
    {
        VERSE_BOUNDINGBOX_TYPE lightSpaceBB0, lightSpaceBB1;
        for (int i = 0; i < 8; ++i) lightSpaceBB0.expandBy(corners[i] * worldToLocal);
        if (refPoints.empty()) return AABB(lightSpaceBB0._min, lightSpaceBB0._max);

        for (size_t i = 0; i < refPoints.size(); ++i)
            lightSpaceBB1.expandBy(refPoints[i] * worldToLocal);
        if (lightSpaceBB1._min[0] > lightSpaceBB0._min[0]) lightSpaceBB0._min[0] = lightSpaceBB1._min[0];
        if (lightSpaceBB1._min[1] > lightSpaceBB0._min[1]) lightSpaceBB0._min[1] = lightSpaceBB1._min[1];
        if (lightSpaceBB1._min[2] > lightSpaceBB0._min[2]) lightSpaceBB0._min[2] = lightSpaceBB1._min[2];
        if (lightSpaceBB1._max[0] < lightSpaceBB0._max[0]) lightSpaceBB0._max[0] = lightSpaceBB1._max[0];
        if (lightSpaceBB1._max[1] < lightSpaceBB0._max[1]) lightSpaceBB0._max[1] = lightSpaceBB1._max[1];
        if (lightSpaceBB1._max[2] < lightSpaceBB0._max[2]) lightSpaceBB0._max[2] = lightSpaceBB1._max[2];
        return AABB(lightSpaceBB0._min, lightSpaceBB0._max);
    }

    bool QuickEventHandler::handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
    {
        if (ea.getEventType() == osgGA::GUIEventAdapter::PUSH)
        {
            int btn = ea.getButton(), modkey = ea.getModKeyMask();
            if (_pushCallbacks.find(btn) != _pushCallbacks.end()) _pushCallbacks[btn](btn, modkey);
        }
        else if (ea.getEventType() == osgGA::GUIEventAdapter::RELEASE)
        {
            int btn = ea.getButton(), modkey = ea.getModKeyMask();
            if (_clickCallbacks.find(btn) != _clickCallbacks.end()) _clickCallbacks[btn](btn, modkey);
        }
        else if (ea.getEventType() == osgGA::GUIEventAdapter::DOUBLECLICK)
        {
            int btn = ea.getButton(), modkey = ea.getModKeyMask();
            if (_dbClickCallbacks.find(btn) != _dbClickCallbacks.end()) _dbClickCallbacks[btn](btn, modkey);
        }
        else if (ea.getEventType() == osgGA::GUIEventAdapter::KEYDOWN)
        {
            int key = ea.getKey();
            if (_keyCallbacks0.find(key) != _keyCallbacks0.end()) _keyCallbacks0[key](key);
        }
        else if (ea.getEventType() == osgGA::GUIEventAdapter::KEYUP)
        {
            int key = ea.getKey();
            if (_keyCallbacks1.find(key) != _keyCallbacks1.end()) _keyCallbacks1[key](key);
        }
        return (_handleCallback != NULL) ? _handleCallback(ea, aa) : false;
    }

    /** ConsoleHandler **/
    static std::mutex g_syncout_mutex;
    struct SyncConsoleOut
    {
        std::unique_lock<std::mutex> _lock;
        SyncConsoleOut() : _lock(std::unique_lock<std::mutex>(g_syncout_mutex)) {}
        template<typename T> SyncConsoleOut& operator<<(const T& _t)
        { std::cout << _t; return *this; }
        SyncConsoleOut& operator<<(std::ostream& (*fp)(std::ostream&))
        { std::cout << fp; return *this; }
    };

    ConsoleHandler::ConsoleHandler(bool showStack)
        : _shaderCallback(NULL), _programCallback(NULL), _handle(NULL), _showStackTrace(showStack)
    {
#ifdef VERSE_WINDOWS
        // https://learn.microsoft.com/en-us/windows/console/console-screen-buffers
        _handle = GetStdHandle(STD_OUTPUT_HANDLE);
#else
        // https://stackoverflow.com/questions/4053837/colorizing-text-in-the-console-with-c
#endif
    }

    void ConsoleHandler::notifyLevel0(osg::NotifySeverity severity, const std::string& message)
    {
        std::string header = message.length() < 5 ? "" : "[FATAL   " + getDateTimeTick() + "] ";
#ifdef VERSE_WINDOWS
        SetConsoleTextAttribute(_handle, FOREGROUND_RED);
        SyncConsoleOut() << header << message;
        SetConsoleTextAttribute(_handle, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
#elif defined(VERSE_WASM)
        SyncConsoleOut() << header << message;
#else
        SyncConsoleOut() << "\033[91m" << header << message << "\033[0m";
#endif
    }

    void ConsoleHandler::notifyLevel1(osg::NotifySeverity severity, const std::string& message)
    {
        std::string header = message.length() < 5 ? "" : "[WARNING " + getDateTimeTick() + "] ";
#ifdef VERSE_WINDOWS
        SetConsoleTextAttribute(_handle, FOREGROUND_RED | FOREGROUND_GREEN);
        SyncConsoleOut() << header << message;
        SetConsoleTextAttribute(_handle, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
#elif defined(VERSE_WASM)
        SyncConsoleOut() << header << message;
#else
        SyncConsoleOut() << "\033[33m" << header << message << "\033[0m";
#endif
    }

    void ConsoleHandler::notifyLevel2(osg::NotifySeverity severity, const std::string& message)
    {
        std::string header = message.length() < 5 ? "" : "[NOTICE  " + getDateTimeTick() + "] ";
#ifdef VERSE_WINDOWS
        SyncConsoleOut() << header << message;
#elif defined(VERSE_WASM)
        SyncConsoleOut() << header << message;
#else
        SyncConsoleOut() << "\033[37m" << header << message << "\033[0m";
#endif
    }

    void ConsoleHandler::notify(osg::NotifySeverity severity, const char* message)
    {
        std::string msg(message);
        if (severity <= osg::NotifySeverity::WARN && _showStackTrace)
            BACKWARD_MESSAGE(msg, 16);

        switch (severity)
        {
        case osg::NotifySeverity::ALWAYS: notifyLevel0(severity, msg); break;
        case osg::NotifySeverity::FATAL: notifyLevel0(severity, msg); break;
        case osg::NotifySeverity::WARN: notifyLevel1(severity, convertInformation(msg)); break;
        case osg::NotifySeverity::NOTICE: notifyLevel2(severity, convertInformation(msg)); break;
        case osg::NotifySeverity::INFO: notifyLevel2(severity, msg); break;
        case osg::NotifySeverity::DEBUG_INFO: notifyLevel3(severity, msg); break;
        case osg::NotifySeverity::DEBUG_FP: notifyLevel3(severity, msg); break;
        default: notifyLevel3(severity, msg); break;
        }
    }

    std::string ConsoleHandler::convertInformation(const std::string& msg)
    {
        size_t pos0 = msg.find("Shader"), pos1 = msg.find("infolog:\n");
        if (pos0 != std::string::npos && pos1 != std::string::npos)
        {
            if (_shaderCallback != NULL)
            {
                GLenum errorShaderType = GL_NONE;
                if (msg.find("FRAGMENT") != std::string::npos) errorShaderType = GL_FRAGMENT_SHADER;
                else if (msg.find("VERTEX") != std::string::npos) errorShaderType = GL_VERTEX_SHADER;
                else if (msg.find("GEOMETRY") != std::string::npos) errorShaderType = GL_GEOMETRY_SHADER;

                size_t nStart = msg.find("\"", pos0); size_t nEnd = msg.find("\"", nStart + 1);
                if (nStart != std::string::npos) return _shaderCallback(
                    errorShaderType, msg.substr(nStart + 1, nEnd - nStart - 1), msg.substr(pos1 + 8));
            }
        }

        pos0 = msg.find("Program");
        if (pos0 != std::string::npos && pos1 != std::string::npos)
        {
            if (_programCallback != NULL)
            {
                size_t nStart = msg.find("\"", pos0); size_t nEnd = msg.find("\"", nStart + 1);
                if (nStart != std::string::npos)
                    return _programCallback(msg.substr(nStart + 1, nEnd - nStart - 1), msg.substr(pos1 + 8));
            }
        }
        return msg;
    }

    std::string ConsoleHandler::getDateTimeTick()
    {
        auto tick = std::chrono::system_clock::now();
        std::time_t posix = std::chrono::system_clock::to_time_t(tick);
        uint64_t millseconds =
            std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count() -
            std::chrono::duration_cast<std::chrono::seconds>(tick.time_since_epoch()).count() * 1000;

        char buf[20], buf2[5];
        std::tm tp = *std::localtime(&posix);
        std::string dateTime{ buf, std::strftime(buf, sizeof(buf), "%F %T", &tp) };
        snprintf(buf2, 5, ".%03d", (int)millseconds);
        return dateTime + std::string(buf2);
    }
}

#if defined(VERSE_X11)
// Xlib defines many generic macros (Status, None, Success, ...) which may conflict with
// names used above, so it is only included here, after all the other implementations
#   include <X11/Xlib.h>
#endif

namespace osgVerse
{
    void obtainScreenResolution(unsigned int& w, unsigned int& h)
    {
        w = 0; h = 0;
#if defined(VERSE_WINDOWS)
        HWND hd = ::GetDesktopWindow(); RECT rect; ::GetWindowRect(hd, &rect);
        w = (unsigned int)(rect.right - rect.left); h = (unsigned int)(rect.bottom - rect.top);
#elif defined(VERSE_X11)
        Display* disp = XOpenDisplay(NULL);
        if (disp != NULL)
        {
            Screen* screen = DefaultScreenOfDisplay(disp);
            w = (unsigned int)screen->width; h = (unsigned int)screen->height;
            XCloseDisplay(disp);
        }
#elif defined(__EMSCRIPTEN__)
        // The browser has no desktop X11/Windows display to query. Use the canvas size when it
        // exists, and the browser screen size otherwise, so the pipeline gets a meaningful
        // default instead of 0 x 0 before the real viewport is known.
        int cw = 0, ch = 0;
        if (emscripten_get_canvas_element_size("#canvas", &cw, &ch) == EMSCRIPTEN_RESULT_SUCCESS &&
            cw > 0 && ch > 0)
        {
            w = (unsigned int)cw; h = (unsigned int)ch;
        }
        else
        {
            int sw = 0, sh = 0;
            emscripten_get_screen_size(&sw, &sh);
            if (sw > 0 && sh > 0)
            {
                w = (unsigned int)sw; h = (unsigned int)sh;
            }
        }
#endif
        if (!w || !h)
        {
            w = osg::DisplaySettings::instance()->getScreenWidth();
            h = osg::DisplaySettings::instance()->getScreenHeight();
        }
        OSG_NOTICE << "[Utilities] Get screen size " << w << " x " << h << "\n";
    }
}
