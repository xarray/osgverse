#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Material>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Version>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <osgText/Text>

#include <readerwriter/FeatureDefinition.h>
#include <bim/BimReader.h>
#include <bim/BimScene.h>
#include <bim/BimSerializers.h>
#include <bim/BimWriter.h>

#include "FragmentsInstancing.h"
#include "FragmentsGpuDriven.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif
// ---------------------------------------------------------------------------
// osgDB plugin around the bim_reader library (git submodule helpers/bim_reader)
//
// Read : IFC / ifczip / NWC / NWD / NWF / RVT / RFA / DWG / DXF / DGN / SVF /
//        SolidWorks / CATIA / STEP / IGES / Tekla (db1,db2,dg) /
//        Archicad (pla,pln,bimx) / Fragments (frag) / SketchUp (skp, VFF 2021+) /
//        AVEVA PDMS/E3D Review (rvm, companion .att auto-loaded) /
//        SmartPlant 3D Review (vue, companion .xml auto-loaded)
//        -> osg::Node. With FragmentsAutoConvert=1 a non-Fragments 3D model is
//        written to a cached .frag and read back through the Fragments reader.
// Write: osg::Node -> DXF (ASCII) / GLB (glTF 2.0) / IFC4 STEP /
//        DWG (R12 AC1009 by default, R2000 AC1015 / R2004 AC1018 via
//        WriteOptions::dwgVersion) / SKP (SketchUp VFF 2021+) / Fragments (frag)
//
// Every node returned by readNode() keeps the BIM semantics in OSG UserData,
// so any visitor / pick handler can query it at any time:
//   root group     bim::ModelInfoObject    (format, project/site/building,
//                                           units, model bounds, extra counters)
//   spatial group  bim::SpatialInfoObject  (kind/name/guid/elevation)
//   element group  bim::ElementInfoObject  (kind/guid/name/typeName/category/
//                                           levelName/hostGuid/materialName/
//                                           sourceClass/nativeTypeId/sourceId)
//                  bim::PropertySetObject (all property and type sets)
//                  bim::TextObject         (text annotations, if any)
//   elements are osg::Group -> osg::MatrixTransform("part") -> osg::Geode
//   ("geometry" with the mesh, or "text" with osgText::Text drawables).
// Helpers: bim::findModelInfo / findSpatialInfo / findElementInfo /
//          findPropertySet / findTexts (see bim/BimScene.h).
//
// Serialization: the constructor calls bim::registerObjectSerializers(), so the
// bim::*Object wrappers exist and .osgt/.osgb keeps the BIM UserData. The small
// osgdb_serializers_bim library re-registers them from a static initializer,
// which is how osgDB auto-loads the wrappers in a process that only opens the
// saved file (see BimSerializerPlugin.cpp).
//
// Vector (FeatureDefinition) support, exposed through readObject/writeObject:
//   readObject : 2D plan data (DWG / DXF drawings, see bim::Scene::is2D()) ->
//                osgVerse::FeatureCollection, one GL_LINES feature per element
//                with GUID/kind/category/level/sourceClass and the drawing
//                colour as user values. Non-planar (3D) models are rejected;
//                use readNode for those. Text annotations are not part of the
//                collection (they stay in the node path, see above).
//   writeObject: osgVerse::FeatureCollection -> DXF plan drawing (one element
//                per feature, polygons are tessellated) or DWG (pre-R13 AC1009).
//
// Plugin options (osgDB::Options string, e.g. "NoGeometry=1 MaxElements=100000",
// or setPluginStringData on an Options object):
//   NoGeometry / NoProperties / NoSpaces / NoGrids / NoProxy :
//       set to 1/true to skip that data on read ("NoProperties" also skips
//       property sets on write)
//   CurveDeflection=x : chord tolerance in metres for curved sampling
//   MaxElements=n     : limit number of elements read (0 = no limit)
//   Units=mm|cm|m|in|ft|<metres> : override the unit declared in the file
//   UnitToMetre=<x>   : same, as metres per drawing unit (e.g. 0.001 for mm)
//   ShowHiddenLayers / IncludePaperSpace / CompanionGeometry / HealShapes :
//       format specific read toggles (DWG/DXF, CATIA, OCCT)
//   MeshAngularDeflection=x : OCCT angular deflection in radians
//   MeshInParallel=0  : OCCT: disable parallel BRep meshing
//   NoProperties=1    : skip property sets on write
//   FragmentsCellSize=x : Fragments: cell size in metres (0 = automatic,
//                        <0 = disable cell grouping)
//   FragmentsCellDistance=x : Fragments: hide cells beyond this distance via
//                        osg::LOD (<=0 = always visible)
//   FragmentsInstancing=1 : Fragments: build GPU-instanced render batches
//                        (requires Pipeline instancing enabled, see FragmentsInstancing.h)
//   FragmentsGpuDriven=1 : Fragments: build the GPU-driven compute-culled indirect
//                        draw layer (forward rendering, desktop GL 4.6; falls back to
//                        the standard scene when unavailable)
//   FragmentsAutoConvert=1 : RVT/NWD/NWC/...: convert the read 3D scene to a
//                        cached .frag file and read it back through the
//                        Fragments reader (so FragmentsCellSize /
//                        FragmentsCellDistance / FragmentsInstancing apply)
//   FragmentsCacheDir=dir : directory for auto-converted .frag caches
//                        (default: <system temp>/osgverse_frag_cache)
//   WriteMaterials=0  : DXF/SKP: skip material/colour records on write
//   FragmentsCompress=0 : Fragments write: skip zlib compression (default 1)
//   IncludeGeometrylessProxies=1 : IFC: keep proxy elements without geometry
//   Schema=IFC4       : IFC write schema name (only IFC4 is implemented)
//   DwgVersion=R12|R2000|R2004 : DWG output version (default R12/AC1009)
//   MetadataJson=0    : do not attach the MetadataJSON user value on read
//   STREAM_FILENAME=x : file name hint for stream input (format detection)
// ---------------------------------------------------------------------------

namespace
{

// The bim::* ObjectWrappers registered below are stored in osgDB::Registry and
// destroyed when the registry is torn down, but their serializer vtables live in
// this shared object. OSG releases its plugin handles during that same teardown,
// so the plugin must be kept mapped until process exit; otherwise destroying the
// wrappers jumps into unloaded code (SIGSEGV in ~ObjectWrapper at __cxa_finalize).
void pinCurrentSharedLibrary(const void* symbol)
{
#if defined(_WIN32)
    HMODULE module = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)symbol, &module);
#else
    Dl_info info;
    if (dladdr(symbol, &info) && info.dli_fname)
    {   // Extra reference, never released: dlclose() from OSG cannot unmap us
        void* handle = dlopen(info.dli_fname, RTLD_NOW | RTLD_NODELETE);
        (void)handle;
    }
    (void)symbol;
#endif
}

bool getBoolOption(const osgDB::Options* options, const char* name, bool& value)
{
    if (!options) return false;
    std::string str = options->getPluginStringData(name);
    if (str.empty()) return false;
    value = (str == "0" || str == "false" || str == "off") ? false : true;
    return true;
}

// "NoXxx" options disable a feature, so the parsed value has to be inverted
// before it reaches the library's include/load flag.
void applyNoOption(const osgDB::Options* options, const char* name, bool& include)
{
    bool skip = false;
    if (getBoolOption(options, name, skip)) include = !skip;
}

bool parseUnitOption(const std::string& text, double& metres)
{
    if (text == "mm") metres = 0.001;
    else if (text == "cm") metres = 0.01;
    else if (text == "m") metres = 1.0;
    else if (text == "in") metres = 0.0254;
    else if (text == "ft") metres = 0.3048;
    else
    {
        char* end = NULL;
        const double value = std::strtod(text.c_str(), &end);
        if (!end || *end != '\0' || value <= 0.0) return false;
        metres = value;
    }
    return true;
}

void applyReadOptions(const osgDB::Options* options, bim::ReadOptions& ro)
{
    if (!options) return;
    applyNoOption(options, "NoGeometry", ro.loadGeometry);
    applyNoOption(options, "NoProperties", ro.loadProperties);
    applyNoOption(options, "NoSpaces", ro.includeSpaces);
    applyNoOption(options, "NoGrids", ro.includeGrids);
    applyNoOption(options, "NoProxy", ro.includeProxyElements);

    bool flag = false;
    if (getBoolOption(options, "ShowHiddenLayers", flag)) ro.showHiddenLayers = flag;
    if (getBoolOption(options, "IncludePaperSpace", flag)) ro.includePaperSpace = flag;
    if (getBoolOption(options, "CompanionGeometry", flag)) ro.loadCompanionGeometry = flag;
    if (getBoolOption(options, "HealShapes", flag)) ro.healShapes = flag;
    if (getBoolOption(options, "MeshInParallel", flag)) ro.meshInParallel = flag;

    std::string str = options->getPluginStringData("CurveDeflection");
    if (!str.empty())
    {
        double deflection = atof(str.c_str());
        if (deflection > 0.0) ro.curveDeflection = deflection;
    }
    str = options->getPluginStringData("MeshAngularDeflection");
    if (!str.empty())
    {
        double deflection = atof(str.c_str());
        if (deflection > 0.0) ro.meshAngularDeflection = deflection;
    }
    str = options->getPluginStringData("MaxElements");
    if (!str.empty()) ro.maxElements = (size_t)atol(str.c_str());
    str = options->getPluginStringData("Units");
    if (!str.empty())
    {
        double metres = 0.0;
        if (parseUnitOption(str, metres)) ro.unitToMetre = metres;
        else OSG_WARN << "[ReaderWriterBIM] Unknown Units option: " << str << std::endl;
    }
    str = options->getPluginStringData("UnitToMetre");
    if (!str.empty())
    {
        double metres = atof(str.c_str());
        if (metres > 0.0) ro.unitToMetre = metres;
    }
    str = options->getPluginStringData("FragmentsCellSize");
    if (!str.empty()) ro.fragmentsCellSize = atof(str.c_str());
    str = options->getPluginStringData("FragmentsCellDistance");
    if (!str.empty()) ro.fragmentsCellDistance = atof(str.c_str());
}

void applyWriteOptions(const osgDB::Options* options, bim::WriteOptions& wo)
{
    wo.writeProperties = true;
    bool noProperties = false;
    if (getBoolOption(options, "NoProperties", noProperties))
        wo.writeProperties = !noProperties;
    bool flag = false;
    if (getBoolOption(options, "WriteMaterials", flag)) wo.writeMaterials = flag;
    if (getBoolOption(options, "FragmentsCompress", flag)) wo.fragCompress = flag;
    if (getBoolOption(options, "IncludeGeometrylessProxies", flag))
        wo.includeGeometrylessProxies = flag;
    if (options)
    {
        std::string schema = options->getPluginStringData("Schema");
        if (!schema.empty()) wo.schema = schema;
        std::string dwgVersion = options->getPluginStringData("DwgVersion");
        if (!dwgVersion.empty()) wo.dwgVersion = dwgVersion;
    }
}

void reportDiagnostics(const bim::ReadResult& result)
{
    for (const bim::Diagnostic& item : result.diagnostics)
    {
        switch (item.level)
        {
        case bim::LogLevel::Error:
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
            break;
        case bim::LogLevel::Warning:
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
            break;
        case bim::LogLevel::Info:
            OSG_INFO << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
            break;
        default: break;
        }
    }
}

// ---------------------------------------------------------------------------
// Fragments auto conversion (RVT/NWD/... -> cached .frag -> Fragments reader)
// ---------------------------------------------------------------------------
uint64_t hashValue64(uint64_t hash, const void* data, size_t size)
{
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i)
    {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

uint64_t hashText64(uint64_t hash, const std::string& text)
{
    hash = hashValue64(hash, text.data(), text.size());
    const unsigned char separator = 0xff;
    return hashValue64(hash, &separator, 1);
}

template <typename T>
uint64_t hashScalar64(uint64_t hash, const T& value)
{
    return hashValue64(hash, &value, sizeof(T));
}

uint64_t sourceReadOptionsHash(const bim::ReadOptions& ro)
{
    uint64_t hash = 1469598103934665603ULL;
    hash = hashText64(hash, "osgverse-frag-autoconvert-v1");
    const bool flags[] = {
        ro.loadGeometry, ro.loadProperties, ro.includeSpaces, ro.includeGrids,
        ro.includeProxyElements, ro.showHiddenLayers, ro.includePaperSpace,
        ro.loadCompanionGeometry, ro.healShapes, ro.meshInParallel
    };
    for (bool flag : flags)
    {
        const unsigned char value = flag ? 1 : 0;
        hash = hashScalar64(hash, value);
    }
    hash = hashScalar64(hash, ro.curveDeflection);
    hash = hashScalar64(hash, ro.meshAngularDeflection);
    hash = hashScalar64(hash, ro.unitToMetre);
    hash = hashScalar64(hash, static_cast<uint64_t>(ro.maxElements));
    return hash;
}

bool fragmentsAutoConvertEnabled(const osgDB::Options* options)
{
    bool enabled = false;
    return getBoolOption(options, "FragmentsAutoConvert", enabled) && enabled;
}

bool shouldAutoConvertScene(const bim::Scene& scene)
{
    const bim::SceneStats& stats = scene.stats();
    if (stats.triangles == 0 || scene.is2D()) return false;
    // Avoid turning a mostly geometryless source (e.g. RVT files where only a
    // tiny fraction of elements has decoded geometry) into a huge metadata-only
    // .frag; keep the direct scene in that case.
    if (stats.elements > 0 && stats.elementsWithGeometry * 10 < stats.elements) return false;
    return true;
}

std::string sanitizeCacheStem(const std::string& stem)
{
    std::string out;
    out.reserve(stem.size());
    for (char c : stem)
    {
        const unsigned char uc = static_cast<unsigned char>(c);
        out += (std::isalnum(uc) || c == '-' || c == '_' || c == '.') ? c : '_';
    }
    return out;
}

bool computeFragmentsCachePath(const std::string& sourceFile, const bim::ReadOptions& ro,
                               const osgDB::Options* options, std::string& cachePath)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path sourcePath(sourceFile);
    fs::path absolute = fs::weakly_canonical(sourcePath, ec);
    if (ec) absolute = sourcePath;
    const uintmax_t size = fs::file_size(sourcePath, ec);
    if (ec) return false;
    const auto mtime = fs::last_write_time(sourcePath, ec);
    if (ec) return false;

    std::string directory;
    if (options) directory = options->getPluginStringData("FragmentsCacheDir");
    if (directory.empty())
    {
        const fs::path temp = fs::temp_directory_path(ec);
        if (ec) return false;
        directory = (temp / "osgverse_frag_cache").string();
    }
    fs::create_directories(directory, ec);
    if (ec) return false;

    uint64_t hash = sourceReadOptionsHash(ro);
    hash = hashText64(hash, absolute.string());
    hash = hashScalar64(hash, static_cast<uint64_t>(size));
    hash = hashScalar64(hash, static_cast<int64_t>(mtime.time_since_epoch().count()));
    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
    std::string stem = sanitizeCacheStem(sourcePath.stem().string());
    if (stem.empty()) stem = "model";
    cachePath = (fs::path(directory) / (stem + "_" + hex + ".frag")).string();
    return true;
}

bool fragmentsCacheUsable(const std::string& cachePath)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_regular_file(cachePath, ec) || ec) return false;
    const uintmax_t size = fs::file_size(cachePath, ec);
    return !ec && size > 8;
}

bool writeFragmentsCacheFile(const std::string& cachePath, const std::vector<uint8_t>& bytes)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const unsigned long long stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string temporary = cachePath + ".tmp." + std::to_string(stamp);
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output.good()) return false;
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        output.close();
        if (!output.good())
        {
            fs::remove(temporary, ec);
            return false;
        }
    }
    fs::rename(temporary, cachePath, ec);
    if (ec)
    {
        fs::remove(cachePath, ec);
        fs::rename(temporary, cachePath, ec);
    }
    if (ec)
    {
        fs::remove(temporary, ec);
        return false;
    }
    return true;
}

void setAutoConvertInfo(bim::ModelInfo& info, const bim::ModelInfo* source,
                        const std::string& sourceFile, const std::string& cacheMode,
                        const std::string& cachePath)
{
    info.file = sourceFile;
    if (source)
    {
        if (!source->application.empty()) info.application = source->application;
        if (!source->appVersion.empty()) info.appVersion = source->appVersion;
        if (!source->projectName.empty()) info.projectName = source->projectName;
        if (!source->projectGuid.empty()) info.projectGuid = source->projectGuid;
        if (!source->siteName.empty()) info.siteName = source->siteName;
        if (!source->buildingName.empty()) info.buildingName = source->buildingName;
        if (!source->coordinateSystem.empty()) info.coordinateSystem = source->coordinateSystem;
        info.trueNorthDegrees = source->trueNorthDegrees;
        if (!source->unitName.empty()) info.unitName = source->unitName;
        if (source->unitToMeter > 0.0) info.unitToMeter = source->unitToMeter;
        for (const auto& pair : source->extra)
            if (!info.extra.count(pair.first)) info.extra[pair.first] = pair.second;
    }
    info.extra["fragments.autoConvert"] = "1";
    if (source)
        info.extra["fragments.autoConvert.sourceFormat"] = bim::toString(source->format);
    else if (!info.extra.count("fragments.autoConvert.sourceFormat"))
    {
        const bim::SourceFormat format = bim::detectFormat(sourceFile);
        info.extra["fragments.autoConvert.sourceFormat"] =
            format == bim::SourceFormat::Unknown ? std::string("Unknown") : std::string(bim::toString(format));
    }
    info.extra["fragments.autoConvert.sourceFile"] = sourceFile;
    info.extra["fragments.autoConvert.cache"] = cacheMode;
    if (!cachePath.empty()) info.extra["fragments.autoConvert.cachePath"] = cachePath;
}

void logWriteDiagnostics(const bim::WriteResult& result)
{
    for (const bim::Diagnostic& item : result.diagnostics)
    {
        if (item.level == bim::LogLevel::Error)
        {
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        }
        else if (item.level == bim::LogLevel::Warning)
        {
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        }
        else
        {
            OSG_INFO << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        }
    }
}

// Converts a freshly read Scene into a .frag payload (optionally caching it on
// disk) and replaces `result` with the scene read back through the Fragments
// reader. Never throws; keeps the original scene when conversion/readback fails.
bool convertSceneToFragments(bim::ReadResult& result, const osgDB::Options* options,
                             const std::string& sourceFile, const std::string& cachePath,
                             bool haveCachePath)
{
    bim::ReadOptions ro;
    applyReadOptions(options, ro);
    const bim::ModelInfo sourceInfo = result.scene.info();
    bim::WriteOptions wo;
    applyWriteOptions(options, wo);

    std::vector<uint8_t> bytes;
    bim::WriteResult writeResult = bim::writeFragmentsMemory(result.scene, bytes, wo);
    logWriteDiagnostics(writeResult);
    if (!writeResult.ok || bytes.empty())
    {
        OSG_WARN << "[ReaderWriterBIM] Fragments auto-convert failed for " << sourceFile
                 << ": " << writeResult.error << "; keeping the source scene." << std::endl;
        return false;
    }

    std::string cacheMode = "memory";
    if (haveCachePath)
    {
        if (writeFragmentsCacheFile(cachePath, bytes)) cacheMode = "written";
        else
            OSG_WARN << "[ReaderWriterBIM] Cannot write Fragments cache " << cachePath
                     << "; using the in-memory conversion only." << std::endl;
    }

    bim::ReadResult converted = bim::readFragmentsMemory(bytes.data(), bytes.size(), sourceFile, ro);
    if (!converted.ok)
    {
        OSG_WARN << "[ReaderWriterBIM] Fragments auto-convert readback failed for " << sourceFile
                 << ": " << converted.error << "; keeping the source scene." << std::endl;
        return false;
    }

    bim::ModelInfo info = converted.scene.info();
    setAutoConvertInfo(info, &sourceInfo, sourceFile, cacheMode, cachePath);
    converted.scene.setInfo(info);
    for (const bim::Diagnostic& item : converted.diagnostics)
    {
        result.diagnostics.push_back(item);
        if (item.level == bim::LogLevel::Error)
        {
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        }
        else if (item.level == bim::LogLevel::Warning)
        {
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        }
    }
    for (const bim::Diagnostic& item : writeResult.diagnostics)
        if (item.level != bim::LogLevel::Info) result.diagnostics.push_back(item);

    OSG_INFO << "[ReaderWriterBIM] " << sourceFile << ": auto-converted to Fragments ("
             << writeResult.elements << " elements, " << writeResult.triangles
             << " triangles, cache=" << cacheMode << ")" << std::endl;
    result.ok = true;
    result.error.clear();
    result.format = bim::SourceFormat::Fragments;
    result.scene = std::move(converted.scene);
    return true;
}

// ---------------------------------------------------------------------------
// Element metadata JSON ("MetadataJSON" user value)
//
// Tiling tools cannot see the typed BIM user data once the scene is baked, so
// every element node also carries a plain JSON copy of its identity and
// property sets. OsgbTileCreator copies it to each tile Drawable and
// SaveScene3dtiles writes it to the b3dm batch table ("user_data").
// ---------------------------------------------------------------------------
void appendJsonString(std::string& out, const std::string& value)
{
    out += '"';
    for (size_t i = 0; i < value.size(); ++i)
    {
        const unsigned char c = (unsigned char)value[i];
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                static const char* hex = "0123456789abcdef";
                out += "\\u00"; out += hex[c >> 4]; out += hex[c & 0x0f];
            }
            else out += (char)c;  // UTF-8 bytes pass through unchanged
            break;
        }
    }
    out += '"';
}

std::string jsonString(const std::string& value)
{
    std::string out; appendJsonString(out, value); return out;
}

std::string propertyValueJson(const bim::PropertyValue& value)
{
    std::ostringstream os;
    switch (value.type())
    {
    case bim::PropertyValue::Type::Bool: return value.asBool() ? "true" : "false";
    case bim::PropertyValue::Type::Int: return std::to_string((long long)value.asInt());
    case bim::PropertyValue::Type::Double:
        os << std::setprecision(15) << value.asDouble(); return os.str();
    case bim::PropertyValue::Type::Vector:
        os << "[" << value.asVector().x << "," << value.asVector().y << ","
           << value.asVector().z << "]"; return os.str();
    case bim::PropertyValue::Type::String: return jsonString(value.asString());
    default: return "null";
    }
}

std::string elementMetadataJson(const bim::Element& element)
{
    std::string out = "{\"guid\":";
    appendJsonString(out, element.guid);
    out += ",\"name\":"; appendJsonString(out, element.name);
    out += ",\"kind\":"; appendJsonString(out, bim::toString(element.kind));
    out += ",\"category\":"; appendJsonString(out, element.category);
    out += ",\"typeName\":"; appendJsonString(out, element.typeName);
    out += ",\"level\":"; appendJsonString(out, element.levelName);
    out += ",\"sourceClass\":"; appendJsonString(out, element.sourceClass);
    out += ",\"nativeTypeId\":"; appendJsonString(out, element.nativeTypeId);
    out += ",\"material\":"; appendJsonString(out, element.materialName);
    out += ",\"sourceId\":" + std::to_string((long long)element.sourceId);

    out += ",\"properties\":{";
    bool firstSet = true;
    const bim::PropertyTable& table = element.properties();
    for (const bim::PropertySet& set : table.sets())
    {
        if (!firstSet) out += ','; firstSet = false;
        appendJsonString(out, set.name); out += ":{";
        bool firstProperty = true;
        for (const bim::Property& property : set.properties)
        {
            if (!firstProperty) out += ','; firstProperty = false;
            appendJsonString(out, property.name); out += ':';
            if (property.unit.empty()) out += propertyValueJson(property.value);
            else
            {
                out += "{\"value\":" + propertyValueJson(property.value);
                out += ",\"unit\":"; appendJsonString(out, property.unit); out += "}";
            }
        }
        out += "}";
    }
    out += "}}";
    return out;
}

void attachElementMetadata(bim::Scene& scene)
{
    for (const std::unique_ptr<bim::Element>& item : scene.elements())
    {
        const bim::Element* element = item.get();
        if (!element || !element->node.valid()) continue;
        element->node->setUserValue("MetadataJSON", elementMetadataJson(*element));
    }
}

// ---------------------------------------------------------------------------
// Rebuild a bim::Scene from an OSG graph previously produced by this library
// (nodes carry bim::ElementInfoObject / SpatialInfoObject / PropertySetObject
// user data), then hand it to the bim writer.
// ---------------------------------------------------------------------------
struct SceneBuilder
{
    bim::Scene& scene;
    std::vector<bim::SpatialDraft> spatialDrafts;
    std::vector<bim::ElementDraft> elementDrafts;

    bool hasBimData(const osg::Node& node) const
    { return bim::findElementInfo(&node) || bim::findSpatialInfo(&node); }

    int addSpatial(const osg::Node& node, int parent)
    {
        bim::SpatialDraft draft;
        draft.parent = parent;
        if (const bim::SpatialInfoObject* info = bim::findSpatialInfo(&node))
        {
            draft.kind = info->info.kind;
            draft.name = info->info.name;
            draft.guid = info->info.guid;
            draft.elevation = info->info.elevation;
        }
        spatialDrafts.push_back(draft);
        return static_cast<int>(spatialDrafts.size()) - 1;
    }

    void collectParts(const osg::Node& node, const osg::Matrixd& matrix,
                      const osg::StateSet* materialStateset, bim::ElementDraft& draft)
    {
        // Material / cull-face state found on the way down wins.
        const osg::StateSet* currentSS = materialStateset;
        if (node.getStateSet() && node.getStateSet()->getAttribute(osg::StateAttribute::MATERIAL))
            currentSS = node.getStateSet();

        osg::Matrixd local = matrix;
        const osg::MatrixTransform* mt =
            dynamic_cast<const osg::MatrixTransform*>(&node);
        if (mt) local = mt->getMatrix() * matrix;  // OSG row-vector convention

        auto addGeometry = [&](const osg::Geometry* geometry)
        {
            bim::Part part;
            if (meshFromGeometry(*geometry, local, part.mesh))
            {
                part.matrix = osg::Matrixd::identity();
                part.material = materialFromStateset(currentSS);
                draft.parts.push_back(part);
            }
        };
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
        const osg::Geometry* geometry = node.asGeometry();
        if (geometry) { addGeometry(geometry); return; }
#else
        if (const osg::Geode* geode = node.asGeode())
        {
            for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
                if (const osg::Drawable* d = geode->getDrawable(i))
                    if (const osg::Geometry* g = d->asGeometry()) addGeometry(g);
            return;
        }
#endif

        const osg::Group* group = node.asGroup();
        if (!group) return;
        for (unsigned int i = 0; i < group->getNumChildren(); ++i)
        {
            const osg::Node* child = group->getChild(i);
            if (hasBimData(*child))
                continue;  // nested element/spatial node, handled separately
            collectParts(*child, local, currentSS, draft);
        }
    }

    static int horizontalFromAlignment(osgText::Text::AlignmentType alignment)
    {
        switch (alignment)
        {
        case osgText::Text::CENTER_TOP:
        case osgText::Text::CENTER_CENTER:
        case osgText::Text::CENTER_BOTTOM:
        case osgText::Text::CENTER_BASE_LINE:
        case osgText::Text::CENTER_BOTTOM_BASE_LINE:
            return 1;
        case osgText::Text::RIGHT_TOP:
        case osgText::Text::RIGHT_CENTER:
        case osgText::Text::RIGHT_BOTTOM:
        case osgText::Text::RIGHT_BASE_LINE:
        case osgText::Text::RIGHT_BOTTOM_BASE_LINE:
            return 2;
        default: return 0;
        }
    }

    static int verticalFromAlignment(osgText::Text::AlignmentType alignment)
    {
        switch (alignment)
        {
        case osgText::Text::LEFT_TOP:
        case osgText::Text::CENTER_TOP:
        case osgText::Text::RIGHT_TOP:
            return 3;
        case osgText::Text::LEFT_CENTER:
        case osgText::Text::CENTER_CENTER:
        case osgText::Text::RIGHT_CENTER:
            return 2;
        case osgText::Text::LEFT_BOTTOM:
        case osgText::Text::CENTER_BOTTOM:
        case osgText::Text::RIGHT_BOTTOM:
            return 1;
        default: return 0;
        }
    }

    static bim::Text textFromLabel(const osgText::Text& label)
    {
        bim::Text text;
        text.value = label.getText().createUTF8EncodedString();
        const osg::Vec3d position = label.getPosition();
        text.position = position;
        text.height = label.getCharacterHeight();
        text.widthFactor = label.getCharacterAspectRatio();
        text.maximumWidth = label.getMaximumWidth();
        text.color = label.getColor();
        text.horizontal = horizontalFromAlignment(label.getAlignment());
        text.vertical = verticalFromAlignment(label.getAlignment());

        double angle = 0.0; osg::Vec3d axis;
        label.getRotation().getRotate(angle, axis);
        text.rotation = (axis.z() < 0.0) ? -angle : angle;
        return text;
    }

    // TextObjects written by bim::Scene are lossless; the drawable fallback
    // recovers text from nodes built by other tools.
    void collectTexts(const osg::Node& node, std::vector<bim::Text>& texts)
    {
        if (const bim::TextObject* object = bim::findTexts(&node))
        {
            texts = object->texts;
            return;
        }

        if (const osg::Geode* geode = node.asGeode())
        {
            for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
            {
                const osgText::Text* label =
                    dynamic_cast<const osgText::Text*>(geode->getDrawable(i));
                if (label) texts.push_back(textFromLabel(*label));
            }
            return;
        }

        const osg::Group* group = node.asGroup();
        if (!group) return;
        for (unsigned int i = 0; i < group->getNumChildren(); ++i)
        {
            const osg::Node* child = group->getChild(i);
            if (!hasBimData(*child)) collectTexts(*child, texts);
        }
    }

    void collectElement(const osg::Node& node, int spatialIndex)
    {
        const bim::ElementInfoObject* info = bim::findElementInfo(&node);
        if (!info) return;

        bim::ElementDraft draft;
        draft.kind = info->info.kind;
        draft.guid = info->info.guid;
        draft.name = info->info.name;
        draft.typeName = info->info.typeName;
        draft.category = info->info.category;
        draft.levelName = info->info.levelName;
        draft.hostGuid = info->info.hostGuid;
        draft.materialName = info->info.materialName;
        draft.sourceClass = info->info.sourceClass;
        draft.nativeTypeId = info->info.nativeTypeId;
        draft.sourceId = info->info.sourceId;
        draft.spatial = spatialIndex;
        if (const bim::PropertySetObject* properties = bim::findPropertySet(&node))
            draft.properties = properties->table;

        collectParts(node, osg::Matrixd::identity(), NULL, draft);
        collectTexts(node, draft.texts);
        if (!draft.parts.empty() || !draft.texts.empty()) elementDrafts.push_back(draft);
    }

    void walk(const osg::Group& group, int spatialIndex)
    {
        for (unsigned int i = 0; i < group.getNumChildren(); ++i)
        {
            const osg::Node* child = group.getChild(i);
            if (bim::findElementInfo(child))
            {
                collectElement(*child, spatialIndex);
            }
            else if (const osg::Group* sub = child->asGroup())
            {
                int next = spatialIndex;
                if (bim::findSpatialInfo(child)) next = addSpatial(*child, spatialIndex);
                walk(*sub, next);
            }
        }
    }

    static bim::Material materialFromStateset(const osg::StateSet* stateset)
    {
        bim::Material material;
        if (!stateset) return material;
        const osg::Material* osgMaterial = dynamic_cast<const osg::Material*>(
            stateset->getAttribute(osg::StateAttribute::MATERIAL));
        if (osgMaterial)
        {
            osg::Vec4 diffuse = osgMaterial->getDiffuse(osg::Material::FRONT);
            material.color = diffuse;
            material.transparency = 1.0f - diffuse.a();
            material.doubleSided = (stateset->getMode(GL_CULL_FACE) & osg::StateAttribute::OFF) != 0;
        }
        return material;
    }

    static void appendTriangleIndices(bim::Mesh& mesh, unsigned int mode,
                                      const std::vector<unsigned int>& indices,
                                      unsigned int start, unsigned int count)
    {
        unsigned int end = std::min(start + count, (unsigned int)indices.size());
        if (mode == GL_TRIANGLES)
        {
            for (unsigned int i = start; i < end; ++i) mesh.indices.push_back(indices[i]);
        }
        else if (mode == GL_TRIANGLE_STRIP)
        {
            for (unsigned int i = start; i + 2 < end; ++i)
            {
                unsigned int a = indices[i], b = indices[i + 1], c = indices[i + 2];
                if (i % 2) std::swap(b, c);
                mesh.addTriangle(a, b, c);
            }
        }
        else if (mode == GL_TRIANGLE_FAN || mode == GL_POLYGON)
        {
            for (unsigned int i = start + 1; i + 1 < end; ++i)
                mesh.addTriangle(indices[start], indices[i], indices[i + 1]);
        }
        else if (mode == GL_LINES)
        {
            for (unsigned int i = start; i + 1 < end; i += 2) mesh.addLine(indices[i], indices[i + 1]);
        }
        else if (mode == GL_LINE_STRIP || mode == GL_LINE_LOOP)
        {
            for (unsigned int i = start; i + 1 < end; ++i) mesh.addLine(indices[i], indices[i + 1]);
            if (mode == GL_LINE_LOOP && count > 2) mesh.addLine(indices[end - 1], indices[start]);
        }
    }

    static void appendSequentialIndices(bim::Mesh& mesh, unsigned int mode,
                                        unsigned int start, unsigned int count)
    {
        std::vector<unsigned int> indices;
        indices.reserve(count);
        for (unsigned int i = 0; i < count; ++i) indices.push_back(start + i);
        appendTriangleIndices(mesh, mode, indices, 0, count);
    }

    static bool meshFromGeometry(const osg::Geometry& geometry, const osg::Matrixd& matrix,
                                 bim::Mesh& mesh)
    {
        const osg::Vec3Array* vertices =
            dynamic_cast<const osg::Vec3Array*>(geometry.getVertexArray());
        if (!vertices || vertices->empty()) return false;

        // Keep only referenced vertices; indices are remapped into local space.
        std::vector<bool> used(vertices->size(), false);
        std::vector<unsigned int> remap(vertices->size(), 0u);
        std::vector<unsigned int> originalIndices;

        for (unsigned int p = 0; p < geometry.getNumPrimitiveSets(); ++p)
        {
            const osg::PrimitiveSet* ps = geometry.getPrimitiveSet(p);
            if (!ps) continue;
            if (const osg::DrawElementsUShort* de =
                    dynamic_cast<const osg::DrawElementsUShort*>(ps))
            {
                for (unsigned int i = 0; i < de->getNumIndices(); ++i)
                {
                    unsigned int v = (*de)[i];
                    if (v < used.size()) { used[v] = true; originalIndices.push_back(v); }
                }
            }
            else if (const osg::DrawElementsUInt* de =
                         dynamic_cast<const osg::DrawElementsUInt*>(ps))
            {
                for (unsigned int i = 0; i < de->getNumIndices(); ++i)
                {
                    unsigned int v = (*de)[i];
                    if (v < used.size()) { used[v] = true; originalIndices.push_back(v); }
                }
            }
            else if (const osg::DrawArrays* da = dynamic_cast<const osg::DrawArrays*>(ps))
            {
                unsigned int first = (unsigned int)da->getFirst();
                unsigned int count = (unsigned int)da->getCount();
                unsigned int end = first + count;
                if (end > (unsigned int)vertices->size()) end = (unsigned int)vertices->size();
                for (unsigned int i = first; i < end; ++i)
                { used[i] = true; originalIndices.push_back(i); }
            }
        }
        if (originalIndices.empty()) return false;

        unsigned int next = 0;
        for (unsigned int i = 0; i < used.size(); ++i)
            if (used[i]) remap[i] = next++;

        mesh.positions.reserve((size_t)next * 3);
        for (unsigned int i = 0; i < vertices->size(); ++i)
        {
            if (!used[i]) continue;
            const osg::Vec3& v = (*vertices)[i];
            osg::Vec3 world = v * matrix;  // OSG row-vector convention
            mesh.positions.push_back(world.x());
            mesh.positions.push_back(world.y());
            mesh.positions.push_back(world.z());
        }

        const osg::Vec3Array* normals =
            dynamic_cast<const osg::Vec3Array*>(geometry.getNormalArray());
        if (normals && normals->size() == vertices->size())
        {
            mesh.normals.reserve((size_t)next * 3);
            for (unsigned int i = 0; i < normals->size(); ++i)
            {
                if (!used[i]) continue;
                const osg::Vec3& n = (*normals)[i];
                osg::Vec3 world = osg::Matrix::transform3x3(n, matrix);
                world.normalize();
                mesh.normals.push_back(world.x());
                mesh.normals.push_back(world.y());
                mesh.normals.push_back(world.z());
            }
        }

        unsigned int cursor = 0;
        for (unsigned int p = 0; p < geometry.getNumPrimitiveSets(); ++p)
        {
            const osg::PrimitiveSet* ps = geometry.getPrimitiveSet(p);
            if (!ps) continue;
            unsigned int mode = ps->getMode();
            if (const osg::DrawElementsUShort* de =
                    dynamic_cast<const osg::DrawElementsUShort*>(ps))
            {
                std::vector<unsigned int> indices;
                indices.reserve(de->getNumIndices());
                for (unsigned int i = 0; i < de->getNumIndices(); ++i)
                    indices.push_back((*de)[i] < remap.size() ? remap[(*de)[i]] : 0u);
                appendTriangleIndices(mesh, mode, indices, 0, (unsigned int)indices.size());
            }
            else if (const osg::DrawElementsUInt* de =
                         dynamic_cast<const osg::DrawElementsUInt*>(ps))
            {
                std::vector<unsigned int> indices;
                indices.reserve(de->getNumIndices());
                for (unsigned int i = 0; i < de->getNumIndices(); ++i)
                    indices.push_back((*de)[i] < remap.size() ? remap[(*de)[i]] : 0u);
                appendTriangleIndices(mesh, mode, indices, 0, (unsigned int)indices.size());
            }
            else if (const osg::DrawArrays* da = dynamic_cast<const osg::DrawArrays*>(ps))
            {
                unsigned int remaining = originalIndices.size() > cursor ?
                    (unsigned int)originalIndices.size() - cursor : 0u;
                unsigned int count = (unsigned int)da->getCount();
                if (count > remaining) count = remaining;
                std::vector<unsigned int> indices;
                indices.reserve(count);
                for (unsigned int i = 0; i < count; ++i)
                    indices.push_back(originalIndices[cursor + i]);
                cursor += count;
                appendTriangleIndices(mesh, mode, indices, 0, count);
            }
        }
        return !mesh.empty();
    }
};

// ---------------------------------------------------------------------------
// 2D plan data <-> FeatureDefinition (osgVerse::FeatureCollection)
//
// Only planar scenes are converted (bim::Scene::is2D()). An element becomes one
// GL_LINES feature holding its line segments and triangle edges in world space;
// BIM identity and the drawing colour travel as feature user values. The
// reverse direction rebuilds one element per feature, tessellating polygons
// through osgVerse::addFeatureToGeometry(), so a FeatureCollection can be
// written as a DXF plan drawing.
// ---------------------------------------------------------------------------
void collectElementGeometry(const osg::Node& node, const osg::Matrixd& matrix,
                            bim::Mesh& mesh, osg::Vec4& color, bool& hasColor)
{
    osg::Matrixd local = matrix;
    const osg::MatrixTransform* mt = dynamic_cast<const osg::MatrixTransform*>(&node);
    if (mt) local = mt->getMatrix() * local;  // OSG row-vector convention

    if (!hasColor && node.getStateSet())
    {
        // Part materials live on the MatrixTransform created by bim::Scene.
        const osg::Material* material = dynamic_cast<const osg::Material*>(
            node.getStateSet()->getAttribute(osg::StateAttribute::MATERIAL));
        if (material) { color = material->getDiffuse(osg::Material::FRONT); hasColor = true; }
    }

    auto addGeometry = [&](const osg::Geometry* geometry)
    {
        bim::Mesh part;
        if (SceneBuilder::meshFromGeometry(*geometry, local, part)) mesh.append(part);
    };
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    const osg::Geometry* geometry = node.asGeometry();
    if (geometry) { addGeometry(geometry); return; }
#else
    if (const osg::Geode* geode = node.asGeode())
    {
        for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
            if (const osg::Drawable* d = geode->getDrawable(i))
                if (const osg::Geometry* g = d->asGeometry()) addGeometry(g);
        return;
    }
#endif

    const osg::Group* group = node.asGroup();
    if (!group) return;
    for (unsigned int i = 0; i < group->getNumChildren(); ++i)
        collectElementGeometry(*group->getChild(i), local, mesh, color, hasColor);
}

void appendMeshEdges(const bim::Mesh& mesh, osgVerse::Feature& feature)
{
    const size_t vertexCount = mesh.vertexCount();
    const auto pointAt = [&mesh](uint32_t index) {
        return osg::Vec3(mesh.positions[index * 3], mesh.positions[index * 3 + 1],
                         mesh.positions[index * 3 + 2]);
    };
    const auto addSegment = [&](uint32_t a, uint32_t b) {
        if (a >= vertexCount || b >= vertexCount) return;
        feature.addPoint(pointAt(a)); feature.addPoint(pointAt(b));
    };

    for (size_t i = 0; i + 1 < mesh.lines.size(); i += 2)
        addSegment(mesh.lines[i], mesh.lines[i + 1]);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
    {
        // 3DFACE / SOLID are filled areas; their outline is part of the vector data.
        addSegment(mesh.indices[i], mesh.indices[i + 1]);
        addSegment(mesh.indices[i + 1], mesh.indices[i + 2]);
        addSegment(mesh.indices[i + 2], mesh.indices[i]);
    }
}

osgVerse::FeatureCollection* sceneToFeatures(const bim::Scene& scene, size_t& skipped)
{
    osg::ref_ptr<osgVerse::FeatureCollection> collection = new osgVerse::FeatureCollection;
    for (const std::unique_ptr<bim::Element>& item : scene.elements())
    {
        const bim::Element* element = item.get();
        if (!element || !element->node.valid()) { ++skipped; continue; }

        bim::Mesh mesh; osg::Vec4 color(0.82f, 0.82f, 0.82f, 1.0f); bool hasColor = false;
        collectElementGeometry(*element->node, osg::Matrixd::identity(), mesh, color, hasColor);
        if (mesh.empty()) { ++skipped; continue; }

        osg::ref_ptr<osgVerse::Feature> feature = new osgVerse::Feature(GL_LINES);
        feature->setName(element->name);
        appendMeshEdges(mesh, *feature);
        if (feature->getPointList().empty()) { ++skipped; continue; }

        feature->setUserValue("guid", element->guid);
        feature->setUserValue("kind", std::string(bim::toString(element->kind)));
        feature->setUserValue("category", element->category);
        feature->setUserValue("level", element->levelName);
        feature->setUserValue("sourceClass", element->sourceClass);
        if (hasColor) feature->setUserValue("color", color);
        collection->push_back(feature.get());
    }
    return collection.release();
}

bim::ElementKind elementKindFromString(const std::string& name)
{
    for (int k = 0; k < static_cast<int>(bim::ElementKind::Count); ++k)
        if (name == bim::toString(static_cast<bim::ElementKind>(k)))
            return static_cast<bim::ElementKind>(k);
    return bim::ElementKind::Proxy;
}

} // namespace

class ReaderWriterBIM : public osgDB::ReaderWriter
{
public:
    ReaderWriterBIM()
    {
        pinCurrentSharedLibrary((const void*)&pinCurrentSharedLibrary);

        // ObjectWrappers for the BIM UserData classes must exist before a node
        // is saved to .osgt/.osgb; register explicitly instead of relying on
        // static initializers of the compiled-in bim_reader sources.
        bim::registerObjectSerializers();

        supportsExtension("verse_bim", "osgVerse pseudo-loader");
        supportsExtension("ifc", "IFC STEP format");
        supportsExtension("ifczip", "Zipped IFC STEP format");
        supportsExtension("nwc", "Navisworks cache format");
        supportsExtension("nwd", "Navisworks document format");
        supportsExtension("nwf", "Navisworks federated format");
        supportsExtension("rvt", "Autodesk Revit project format");
        supportsExtension("rfa", "Autodesk Revit family format");
        supportsExtension("dwg", "AutoCAD drawing format");
        supportsExtension("dxf", "AutoCAD interchange format");
        supportsExtension("svf", "Autodesk SVF (LMV) scene package");
        supportsExtension("f2d", "Autodesk Forge 2D (F2D) drawing package");
        supportsExtension("dgn", "MicroStation DGN (V8 compound file / legacy V7 ISFF)");
        supportsExtension("sldprt", "SolidWorks part (container/properties; optional cadmpeg STEP geometry)");
        supportsExtension("sldasm", "SolidWorks assembly (container/properties; B-rep not decoded)");
        supportsExtension("slddrw", "SolidWorks drawing (container/properties; B-rep not decoded)");
        supportsExtension("catpart", "CATIA V5 part (container/properties; optional companion/cadmpeg geometry)");
        supportsExtension("catproduct", "CATIA V5 product (container/properties; optional companion geometry)");
        supportsExtension("catdrawing", "CATIA V5 drawing (container/properties; B-rep not decoded)");
        supportsExtension("step", "STEP Part 21 (requires the OpenCASCADE backend)");
        supportsExtension("stp", "STEP Part 21 (requires the OpenCASCADE backend)");
        supportsExtension("p21", "STEP Part 21 exchange file (requires the OpenCASCADE backend)");
        supportsExtension("iges", "IGES (requires the OpenCASCADE backend)");
        supportsExtension("igs", "IGES (requires the OpenCASCADE backend)");
        supportsExtension("db1", "Tekla Structures model database (proxy box geometry)");
        supportsExtension("db2", "Tekla Structures model records");
        supportsExtension("dg", "Tekla Structures drawing container (header only)");
        supportsExtension("pla", "Graphisoft Archicad FDB container (object directory)");
        supportsExtension("pln", "Graphisoft Archicad FDB container (object directory)");
        supportsExtension("bimx", "Graphisoft Archicad BIMx bundle (cover only)");
        supportsExtension("frag", "That Open Fragments (FlatBuffers BIM, .frag)");
        supportsExtension("skp", "SketchUp model (VFF 2021+; classic pre-2021 containers unsupported)");
        supportsExtension("rvm", "AVEVA PDMS/E3D Review model (companion .att auto-loaded)");
        supportsExtension("vue", "SmartPlant 3D / SmartPlant Review model (companion .xml auto-loaded)");
        supportsExtension("glb", "glTF 2.0 binary (write)");
        supportsOption("NoGeometry", "Skip geometry on read. Default: 0");
        supportsOption("NoProperties", "Skip property sets on read/write. Default: 0");
        supportsOption("NoSpaces", "Skip IFC spaces on read. Default: 0");
        supportsOption("NoGrids", "Skip IFC grids on read. Default: 0");
        supportsOption("NoProxy", "Skip proxy elements on read. Default: 0");
        supportsOption("CurveDeflection", "Chord tolerance in metres for curved sampling");
        supportsOption("MaxElements", "Maximum number of elements to read (0 = no limit)");
        supportsOption("Units", "Override the drawing unit (mm|cm|m|in|ft or metres per unit)");
        supportsOption("UnitToMetre", "Metres per drawing unit, e.g. 0.001 for millimetres");
        supportsOption("ShowHiddenLayers", "DWG/DXF: draw entities on hidden or frozen layers. Default: 0");
        supportsOption("IncludePaperSpace", "DWG/DXF: include paper-space layout blocks. Default: 0");
        supportsOption("CompanionGeometry", "Use same-stem STEP/IGES or cadmpeg for CATPart/SLDPRT "
                                            "when the backend is available. Default: 0");
        supportsOption("HealShapes", "OCCT: run ShapeFix_Shape before meshing. Default: 0");
        supportsOption("MeshAngularDeflection", "OCCT: angular deflection in radians for B-rep meshing");
        supportsOption("MeshInParallel", "OCCT: mesh B-rep faces in parallel. Default: 1");
        supportsOption("FragmentsCellSize", "Fragments: cell size in metres (0 = automatic, <0 = disable)");
        supportsOption("FragmentsCellDistance", "Fragments: hide cells beyond this distance via osg::LOD (<=0 = always visible)");
        supportsOption("FragmentsInstancing", "Fragments: build GPU-instanced render batches "
                                              "(requires Pipeline instancing enabled). Default: 0");
        supportsOption("FragmentsGpuDriven", "Fragments: build the GPU-driven compute-culled "
                                             "indirect draw layer (forward rendering, GL 4.6). Default: 0");
        supportsOption("FragmentsGpuCulling", "FragmentsGpuDriven: frustum-cull instances in the "
                                              "compute pass. Default: 1");
        supportsOption("FragmentsAutoConvert", "RVT/NWD/NWC/...: auto-convert the read 3D scene to a "
                                               "cached .frag and read it back through the Fragments reader. Default: 0");
        supportsOption("FragmentsCacheDir", "FragmentsAutoConvert: directory for cached .frag files "
                                            "(default: <system temp>/osgverse_frag_cache)");
        supportsOption("FragmentsCompress", "Fragments write: zlib-compress output. Default: 1");
        supportsOption("WriteMaterials", "DXF/SKP: write material colours on output. Default: 1");
        supportsOption("IncludeGeometrylessProxies", "IFC: keep proxy elements without geometry. Default: 0");
        supportsOption("Schema", "IFC: output schema name (only IFC4 is implemented)");
        supportsOption("DwgVersion", "DWG output version: R12 (AC1009, default), R2000 (AC1015) or R2004 (AC1018)");
        supportsOption("MetadataJson", "Attach element identity/properties as a MetadataJSON user "
                                       "value for tiling tools. Default: 1");
        supportsOption("STREAM_FILENAME", "File name hint for stream input (format detection)");
    }

    virtual const char* className() const
    { return "[osgVerse] BIM (IFC/NWC/NWD/NWF/RVT/DWG/DXF/DGN/SVF/F2D/Tekla/Archicad/"
             "SolidWorks/CATIA/STEP/IGES/Fragments/SketchUp/RVM/VUE) reader & writer"; }

    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";
        if (ext == "verse_bim")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        return fileName;
    }

    // Write counterpart: strips the "verse_bim" pseudo extension without gating on
    // the read extensions (e.g. "glb" is write-only for this plugin).
    std::string getRealWriteFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (ext == "verse_bim")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        return fileName;
    }

    virtual ReadResult readObject(const std::string& path, const Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext);  // strips "verse_bim" pseudo ext
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;
        if (fileName.empty()) return ReadResult::FILE_NOT_FOUND;

        bim::ReadResult result;
        if (!readScene(fileName, options, result)) return ReadResult::ERROR_IN_READING_FILE;
        if (!result.scene.is2D())
        {
            OSG_WARN << "[ReaderWriterBIM] " << fileName << " is not 2D (planar) data: "
                     << "FeatureCollection output is only defined for plan drawings; "
                     << "use readNodeFile() for 3D models." << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        size_t skipped = 0;
        osgVerse::FeatureCollection* collection = sceneToFeatures(result.scene, skipped);
        OSG_INFO << "[ReaderWriterBIM] " << fileName << ": " << collection->features.size()
                 << " features (" << skipped << " elements without geometry)" << std::endl;
        return collection;
    }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext);
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;
        if (fileName.empty()) return ReadResult::FILE_NOT_FOUND;

        bim::ReadResult result;
        if (!readScene(fileName, options, result)) return ReadResult::ERROR_IN_READING_FILE;
        return finishNode(result, options);
    }

    virtual ReadResult readObject(std::istream& stream, const Options* options) const
    {
        bim::ReadResult result;
        if (!readScene(stream, options, result)) return ReadResult::ERROR_IN_READING_FILE;
        if (!result.scene.is2D())
        {
            OSG_WARN << "[ReaderWriterBIM] Stream is not 2D (planar) data: FeatureCollection "
                     << "output is only defined for plan drawings; use readNode() for 3D models."
                     << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        size_t skipped = 0;
        osgVerse::FeatureCollection* collection = sceneToFeatures(result.scene, skipped);
        OSG_INFO << "[ReaderWriterBIM] " << collection->features.size() << " features ("
                 << skipped << " elements without geometry)" << std::endl;
        return collection;
    }

    virtual ReadResult readNode(std::istream& stream, const Options* options) const
    {
        bim::ReadResult result;
        if (!readScene(stream, options, result)) return ReadResult::ERROR_IN_READING_FILE;
        return finishNode(result, options);
    }

    virtual WriteResult writeObject(const osg::Object& object, const std::string& path,
                                    const Options* options) const
    {
        if (const osgVerse::FeatureCollection* features =
                dynamic_cast<const osgVerse::FeatureCollection*>(&object))
            return writeFeatures(*features, path, options);

#if OSG_VERSION_GREATER_THAN(3, 3, 0)
        const osg::Node* node = object.asNode();
#else
        const osg::Node* node = dynamic_cast<const osg::Node*>(&object);
#endif
        if (!node) return WriteResult::ERROR_IN_WRITING_FILE;

        // Accepts the "xxx.dxf.verse_bim" pseudo path as well as the extension alias.
        std::string ext;
        const std::string fileName = getRealWriteFileName(path, ext);
        if (ext != "dxf" && ext != "glb" && ext != "ifc" &&
            ext != "dwg" && ext != "skp" && ext != "frag") return WriteResult::FILE_NOT_HANDLED;

        bim::Scene scene;
        // Keep model metadata (units, project/site/building, format specific
        // extras) that readNode() left on the root node, so a read->write
        // round trip does not silently fall back to metres / defaults.
        if (const bim::ModelInfoObject* modelInfo = bim::findModelInfo(node))
            scene.setInfo(modelInfo->info);
        scene.info().file = fileName;
        if (ext == "dxf") scene.info().format = bim::SourceFormat::Dxf;
        else if (ext == "ifc") scene.info().format = bim::SourceFormat::Ifc;
        else if (ext == "dwg") scene.info().format = bim::SourceFormat::Dwg;
        else if (ext == "skp") scene.info().format = bim::SourceFormat::Skp;

        SceneBuilder builder{ scene };
        if (const osg::Group* group = node->asGroup())
        {
            int rootSpatial = -1;
            if (bim::findSpatialInfo(node)) rootSpatial = builder.addSpatial(*node, -1);
            builder.walk(*group, rootSpatial);
        }
        scene.buildSpatialTree(builder.spatialDrafts);
        for (bim::ElementDraft& draft : builder.elementDrafts)
            scene.addElement(std::move(draft));
        scene.computeStats();

        bim::WriteOptions wo; applyWriteOptions(options, wo);

        bim::WriteResult result = bim::writeFile(scene, fileName, wo);
        for (const bim::Diagnostic& item : result.diagnostics)
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        if (!result.ok) { OSG_WARN << "[ReaderWriterBIM] Write failed: " << result.error << std::endl; }
        else
            OSG_NOTICE << "[ReaderWriterBIM] Wrote " << result.elements << " elements / "
                       << result.triangles << " triangles to " << fileName << std::endl;
        return result.ok ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

    virtual WriteResult writeNode(const osg::Node& node, const std::string& path,
                                  const Options* options) const
    { return writeObject(node, path, options); }

protected:
    osg::Node* finishNode(bim::ReadResult& result, const Options* options) const
    {
        // Tiling tools only see plain OSG data, so expose the element identity
        // and property sets as a JSON user value (MetadataJson=0 disables it)
        bool withJson = true, value = false;
        if (getBoolOption(options, "MetadataJson", value)) withJson = value;
        if (withJson) attachElementMetadata(result.scene);

        // Optional GPU-driven render layer for Fragments: compute culling + per-batch
        // instance compaction + multi-draw indirect. Forward rendering only; when the
        // layer cannot be prepared the B-plan instancing layer below is still tried.
        bool gpuDriven = false, gpuDrivenBuilt = false;
        if (result.scene.info().format == bim::SourceFormat::Fragments &&
            getBoolOption(options, "FragmentsGpuDriven", gpuDriven) && gpuDriven)
        {
            double maxDistance = 0.0;
            std::string distText = options ? options->getPluginStringData("FragmentsCellDistance") : std::string();
            if (!distText.empty()) maxDistance = atof(distText.c_str());
            bool gpuCulling = true, gpuCullingFlag = false;
            if (getBoolOption(options, "FragmentsGpuCulling", gpuCullingFlag)) gpuCulling = gpuCullingFlag;
            bim_plugin::FragmentsGpuDrivenStats stats =
                bim_plugin::buildFragmentsGpuDrivenLayer(result.scene.root(), maxDistance, gpuCulling, true);
            result.scene.setExtra("fragments.gpuDriven.valid", stats.valid ? "1" : "0");
            result.scene.setExtra("fragments.gpuDriven.parts", std::to_string(stats.parts));
            result.scene.setExtra("fragments.gpuDriven.batches", std::to_string(stats.batches));
            result.scene.setExtra("fragments.gpuDriven.instances", std::to_string(stats.instances));
            result.scene.setExtra("fragments.gpuDriven.groups", std::to_string(stats.groups));
            result.scene.setExtra("fragments.gpuDriven.prototypes", std::to_string(stats.prototypes));
            result.scene.setExtra("fragments.gpuDriven.vertices", std::to_string(stats.vertices));
            result.scene.setExtra("fragments.gpuDriven.triangles", std::to_string(stats.triangles));
            result.scene.setExtra("fragments.gpuDriven.skippedParts", std::to_string(stats.skippedParts));
            gpuDrivenBuilt = stats.valid;
        }

        // Optional B-plan render layer for Fragments: merge repeated prototype
        // samples into instanced osg::Geometry batches. The semantic tree stays
        // intact and is used by writers/picking; the default path remains A.
        bool instancing = false;
        if (!gpuDrivenBuilt && result.scene.info().format == bim::SourceFormat::Fragments &&
            getBoolOption(options, "FragmentsInstancing", instancing) && instancing)
        {
            bim_plugin::FragmentsInstancingStats stats =
                bim_plugin::buildFragmentsInstancingLayer(result.scene.root(), true);
            result.scene.setExtra("fragments.instancing.valid", stats.valid ? "1" : "0");
            result.scene.setExtra("fragments.instancing.parts", std::to_string(stats.parts));
            result.scene.setExtra("fragments.instancing.batches", std::to_string(stats.batches));
            result.scene.setExtra("fragments.instancing.instances", std::to_string(stats.instances));
            result.scene.setExtra("fragments.instancing.hiddenParts", std::to_string(stats.hiddenParts));
            result.scene.setExtra("fragments.instancing.drawCallsBefore",
                                  std::to_string(stats.drawCallsBefore));
            result.scene.setExtra("fragments.instancing.drawCallsAfter",
                                  std::to_string(stats.drawCallsAfter));
        }
        return result.scene.root();
    }

    bool readSceneDirect(const std::string& fileName, const Options* options, const bim::ReadOptions& ro,
                         bim::ReadResult& result) const
    {
        (void)options;
        result = bim::readFile(fileName, ro);
        if (!result.ok)
        {
            OSG_WARN << "[ReaderWriterBIM] Failed to read " << fileName << ": "
                     << result.error << std::endl;
            reportDiagnostics(result);
            return false;
        }
        reportDiagnostics(result);
        OSG_INFO << "[ReaderWriterBIM] " << fileName << ": " << result.summary()
                 << " (" << result.seconds << " s)" << std::endl;
        return true;
    }

    bool readScene(const std::string& fileName, const Options* options, bim::ReadResult& result) const
    {
        bim::ReadOptions ro; applyReadOptions(options, ro);
        const bool isFragments = osgDB::getLowerCaseFileExtension(fileName) == "frag";
        if (fragmentsAutoConvertEnabled(options) && !isFragments)
        {
            std::string cachePath;
            const bool haveCachePath = computeFragmentsCachePath(fileName, ro, options, cachePath);
            if (haveCachePath && fragmentsCacheUsable(cachePath))
            {
                bim::ReadResult cached = bim::readFragments(cachePath, ro);
                if (cached.ok)
                {
                    bim::ModelInfo info = cached.scene.info();
                    setAutoConvertInfo(info, nullptr, fileName, "hit", cachePath);
                    cached.scene.setInfo(info);
                    cached.format = bim::SourceFormat::Fragments;
                    reportDiagnostics(cached);
                    OSG_INFO << "[ReaderWriterBIM] " << fileName
                             << ": loaded auto-converted Fragments cache " << cachePath
                             << " (" << cached.summary() << ")" << std::endl;
                    result = std::move(cached);
                    return true;
                }
                OSG_WARN << "[ReaderWriterBIM] Ignoring unreadable Fragments cache " << cachePath
                         << ": " << cached.error << std::endl;
            }

            if (!readSceneDirect(fileName, options, ro, result)) return false;
            if (shouldAutoConvertScene(result.scene))
                convertSceneToFragments(result, options, fileName, cachePath, haveCachePath);
            else if (fragmentsAutoConvertEnabled(options))
                OSG_INFO << "[ReaderWriterBIM] " << fileName
                         << ": auto-convert skipped (triangles=" << result.scene.stats().triangles
                         << ", geometry elements=" << result.scene.stats().elementsWithGeometry
                         << "/" << result.scene.stats().elements << ")" << std::endl;
            return true;
        }
        return readSceneDirect(fileName, options, ro, result);
    }

    bool readScene(std::istream& stream, const Options* options, bim::ReadResult& result) const
    {
        // The stream entry has no file name of its own; OSG passes it through
        // the STREAM_FILENAME plugin option (same convention as osgdb_mesh).
        // It is used for extension based format detection, NWF sibling model
        // resolution and diagnostics, and does not have to exist on disk.
        bim::ReadSource source;
        if (options) source.name = options->getPluginStringData("STREAM_FILENAME");

        bim::ReadOptions ro; applyReadOptions(options, ro);
        result = bim::readStream(stream, source, ro);
        if (!result.ok) { reportDiagnostics(result); return false; }
        reportDiagnostics(result);
        if (fragmentsAutoConvertEnabled(options)
            && result.scene.info().format != bim::SourceFormat::Fragments
            && shouldAutoConvertScene(result.scene))
        {
            const std::string sourceFile = source.name.empty() ? std::string("stream") : source.name;
            convertSceneToFragments(result, options, sourceFile, std::string(), false);
        }
        return true;
    }

    // osgVerse::FeatureCollection -> DXF/DWG plan drawing: one element per
    // feature, geometry tessellated by osgVerse::addFeatureToGeometry().
    WriteResult writeFeatures(const osgVerse::FeatureCollection& features, const std::string& path,
                              const Options* options) const
    {
        std::string ext;
        const std::string fileName = getRealWriteFileName(path, ext);
        if (ext != "dxf" && ext != "dwg") return WriteResult::FILE_NOT_HANDLED;

        bim::Scene scene;
        scene.info().file = fileName;
        scene.info().format = (ext == "dwg") ? bim::SourceFormat::Dwg : bim::SourceFormat::Dxf;
        scene.info().application = "osgVerse";
        scene.info().unitName = "m";
        scene.info().unitToMeter = 1.0;

        size_t skipped = 0;
        for (size_t i = 0; i < features.features.size(); ++i)
        {
            osgVerse::Feature* feature = features.features[i].get();
            if (!feature) { ++skipped; continue; }

            // Polygons are tessellated here; points / empty features end up with
            // an empty mesh and are reported as skipped.
            osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
            osgVerse::addFeatureToGeometry(*feature, geometry.get(), true);
            bim::Mesh mesh;
            SceneBuilder::meshFromGeometry(*geometry, osg::Matrixd::identity(), mesh);
            if (mesh.empty()) { ++skipped; continue; }

            std::string guid, category, kindName;
            osg::Vec4 color(0.82f, 0.82f, 0.82f, 1.0f);
            feature->getUserValue("guid", guid);
            feature->getUserValue("category", category);
            feature->getUserValue("kind", kindName);
            feature->getUserValue("color", color);

            bim::ElementDraft draft;
            draft.kind = elementKindFromString(kindName);
            draft.guid = guid.empty() ? "feature-" + std::to_string(i) : guid;
            draft.name = feature->getName().empty() ? draft.guid : feature->getName();
            draft.category = category.empty() ? "0" : category;
            draft.materialName = draft.category;
            draft.sourceClass = "Feature";

            bim::Part part;
            part.mesh = std::move(mesh);
            part.matrix = osg::Matrixd::identity();
            part.material.color = color;
            part.material.name = draft.materialName;
            part.material.doubleSided = true;
            draft.parts.push_back(std::move(part));
            scene.addElement(std::move(draft));
        }
        scene.computeStats();

        bim::WriteOptions wo; applyWriteOptions(options, wo);

        bim::WriteResult result = bim::writeFile(scene, fileName, wo);
        for (const bim::Diagnostic& item : result.diagnostics)
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        if (!result.ok)
        {
            OSG_WARN << "[ReaderWriterBIM] Write failed: " << result.error << std::endl;
            return WriteResult::ERROR_IN_WRITING_FILE;
        }

        OSG_NOTICE << "[ReaderWriterBIM] Wrote " << scene.stats().elements << " vector elements / "
                   << result.triangles << " triangles / " << result.lines
                   << " line segments to " << fileName << std::endl;
        if (skipped > 0)
            OSG_WARN << "[ReaderWriterBIM] " << skipped << " features had no writable geometry "
                     << "(point features are not supported by the DXF writer)" << std::endl;
        return WriteResult::FILE_SAVED;
    }

    bool acceptsExtension(const std::string& ext) const
    {
        return ext == "ifc" || ext == "ifczip" || ext == "nwc" || ext == "nwd" ||
               ext == "nwf" || ext == "rvt" || ext == "rfa" || ext == "dwg" ||
               ext == "dxf" || ext == "svf" || ext == "f2d" || ext == "verse_bim" ||
               ext == "dgn" || ext == "sldprt" || ext == "sldasm" || ext == "slddrw" ||
               ext == "catpart" || ext == "catproduct" || ext == "catdrawing" ||
               ext == "step" || ext == "stp" || ext == "p21" ||
               ext == "iges" || ext == "igs" ||
               ext == "db1" || ext == "db2" || ext == "dg" ||
               ext == "pla" || ext == "pln" || ext == "bimx" || ext == "frag" ||
               ext == "skp" || ext == "rvm" || ext == "vue";
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_bim, ReaderWriterBIM)
