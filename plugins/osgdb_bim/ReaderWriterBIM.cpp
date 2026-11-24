#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Material>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>

#include <bim/BimReader.h>
#include <bim/BimScene.h>
#include <bim/BimWriter.h>

#include <fstream>
#include <map>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// osgDB plugin around the bim_reader library (git submodule helpers/bim_reader)
//
// Read : IFC / ifczip / NWC / NWD / NWF / RVT / RFA / DWG / DXF / SVF -> osg::Node
// Write: osg::Node -> DXF (ASCII) / GLB (glTF 2.0) / IFC4 STEP
//
// Plugin options (osgDB::Options string or plugin string data):
//   NoGeometry / NoProperties / NoSpaces / NoGrids / NoProxy : skip data on read
//   CurveDeflection=x : chord tolerance in metres for curved sampling
//   MaxElements=n     : limit number of elements read (0 = no limit)
//   NoProperties      : skip property sets on write
// ---------------------------------------------------------------------------

namespace
{

bool getBoolOption(const osgDB::Options* options, const char* name, bool& value)
{
    if (!options) return false;
    std::string str = options->getPluginStringData(name);
    if (str.empty()) return false;
    value = (str == "0" || str == "false" || str == "off") ? false : true;
    return true;
}

void applyReadOptions(const osgDB::Options* options, bim::ReadOptions& ro)
{
    if (!options) return;
    getBoolOption(options, "NoGeometry", ro.loadGeometry);
    getBoolOption(options, "NoProperties", ro.loadProperties);
    getBoolOption(options, "NoSpaces", ro.includeSpaces);
    getBoolOption(options, "NoGrids", ro.includeGrids);
    getBoolOption(options, "NoProxy", ro.includeProxyElements);

    std::string str = options->getPluginStringData("CurveDeflection");
    if (!str.empty())
    {
        double deflection = atof(str.c_str());
        if (deflection > 0.0) ro.curveDeflection = deflection;
    }
    str = options->getPluginStringData("MaxElements");
    if (!str.empty()) ro.maxElements = (size_t)atol(str.c_str());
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

        const osg::Geometry* geometry = node.asGeometry();
        if (geometry)
        {
            bim::Part part;
            if (meshFromGeometry(*geometry, local, part.mesh))
            {
                part.matrix = osg::Matrixd::identity();
                part.material = materialFromStateset(currentSS);
                draft.parts.push_back(part);
            }
            return;
        }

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
        draft.sourceId = info->info.sourceId;
        draft.spatial = spatialIndex;
        if (const bim::PropertySetObject* properties = bim::findPropertySet(&node))
            draft.properties = properties->table;

        collectParts(node, osg::Matrixd::identity(), NULL, draft);
        if (!draft.parts.empty()) elementDrafts.push_back(draft);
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

} // namespace

class ReaderWriterBIM : public osgDB::ReaderWriter
{
public:
    ReaderWriterBIM()
    {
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
        supportsExtension("glb", "glTF 2.0 binary (write)");
        supportsOption("NoGeometry", "Skip geometry on read. Default: 0");
        supportsOption("NoProperties", "Skip property sets on read/write. Default: 0");
        supportsOption("NoSpaces", "Skip IFC spaces on read. Default: 0");
        supportsOption("NoGrids", "Skip IFC grids on read. Default: 0");
        supportsOption("NoProxy", "Skip proxy elements on read. Default: 0");
        supportsOption("CurveDeflection", "Chord tolerance in metres for curved sampling");
        supportsOption("MaxElements", "Maximum number of elements to read (0 = no limit)");
    }

    virtual const char* className() const
    { return "[osgVerse] BIM (IFC/NWC/NWD/NWF/RVT/DWG/DXF/SVF) reader & writer"; }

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

    virtual ReadResult readObject(const std::string& path, const Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext);  // strips "verse_bim" pseudo ext
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;
        if (fileName.empty()) return ReadResult::FILE_NOT_FOUND;
        return readBimFile(fileName, options);
    }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    { return readObject(path, options); }

    virtual ReadResult readObject(std::istream& stream, const Options* options) const
    {
        // The stream entry has no reliable file name in this OSG version; format
        // detection therefore relies on the data magic. SVF is a multi-file
        // bundle and cannot be read from a single stream.
        bim::ReadOptions ro; applyReadOptions(options, ro);
        bim::ReadResult result = bim::readStream(stream, bim::ReadSource{}, ro);
        if (!result.ok) { reportDiagnostics(result); return ReadResult::ERROR_IN_READING_FILE; }
        reportDiagnostics(result);
        return result.scene.root();
    }

    virtual WriteResult writeObject(const osg::Object& object, const std::string& path,
                                    const Options* options) const
    {
        const osg::Node* node = object.asNode();
        if (!node) return WriteResult::ERROR_IN_WRITING_FILE;

        std::string ext = osgDB::getLowerCaseFileExtension(path);
        if (ext != "dxf" && ext != "glb" && ext != "ifc") return WriteResult::FILE_NOT_HANDLED;

        bim::Scene scene;
        scene.info().file = path;
        if (ext == "dxf") scene.info().format = bim::SourceFormat::Dxf;
        if (ext == "ifc") scene.info().format = bim::SourceFormat::Ifc;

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

        bim::WriteOptions wo;
        bool writeProperties = true;
        getBoolOption(options, "NoProperties", writeProperties);
        wo.writeProperties = writeProperties;

        bim::WriteResult result = bim::writeFile(scene, path, wo);
        for (const bim::Diagnostic& item : result.diagnostics)
            OSG_WARN << "[ReaderWriterBIM] " << item.code << ": " << item.message << std::endl;
        if (!result.ok) { OSG_WARN << "[ReaderWriterBIM] Write failed: " << result.error << std::endl; }
        else
            OSG_NOTICE << "[ReaderWriterBIM] Wrote " << result.elements << " elements / "
                       << result.triangles << " triangles to " << path << std::endl;
        return result.ok ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

    virtual WriteResult writeNode(const osg::Node& node, const std::string& path,
                                  const Options* options) const
    { return writeObject(node, path, options); }

protected:
    ReadResult readBimFile(const std::string& fileName, const Options* options) const
    {
        if (fileName.empty()) return ReadResult::FILE_NOT_FOUND;

        bim::ReadOptions ro; applyReadOptions(options, ro);
        bim::ReadResult result = bim::readFile(fileName, ro);
        if (!result.ok)
        {
            OSG_WARN << "[ReaderWriterBIM] Failed to read " << fileName << ": "
                     << result.error << std::endl;
            reportDiagnostics(result);
            return ReadResult::ERROR_IN_READING_FILE;
        }
        reportDiagnostics(result);
        OSG_INFO << "[ReaderWriterBIM] " << fileName << ": " << result.summary()
                 << " (" << result.seconds << " s)" << std::endl;
        return result.scene.root();
    }

    bool acceptsExtension(const std::string& ext) const
    {
        return ext == "ifc" || ext == "ifczip" || ext == "nwc" || ext == "nwd" ||
               ext == "nwf" || ext == "rvt" || ext == "rfa" || ext == "dwg" ||
               ext == "dxf" || ext == "svf" || ext == "verse_bim";
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_bim, ReaderWriterBIM)
