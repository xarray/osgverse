#include <osg/io_utils>
#include <osg/Version>
#include <osg/BlendFunc>
#include <osg/Material>
#include <osg/Texture2D>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/MatrixTransform>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <vector>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>

#define TINYOBJLOADER_IMPLEMENTATION
#define TINYOBJLOADER_STREAM_READER_MAX_BYTES (size_t(2048) * size_t(1024) * size_t(1024))
#include "3rdparty/tiny_obj_loader.h"
#include "modeling/Utilities.h"
#include <unordered_map>

extern osg::Node* readMeshScenePLY(std::istream& fin, const std::string& dir, const osgDB::Options* options);
extern bool writeMeshScenePLY(const osg::Node& node, std::ostream& fout, const osgDB::Options* options);

class ReaderWriterMesh : public osgDB::ReaderWriter
{
public:
    ReaderWriterMesh()
    {
        supportsExtension("verse_mesh", "osgVerse pseudo-loader");
        supportsExtension("obj", "Wavefront OBJ format");
        supportsExtension("ply", "Stanford Polygon Format");
        supportsExtension("stl", "STereoLithography STL format");
        supportsExtension("off", "OFF format");
        supportsOption("WriteImageHint=<hint>", "Export option: Hint of writing image for OBJ format: "
                       "<WriteToDisk> writes the image file to the same folder of MTL; "
                       "<OnlyFileName> writes only the filename to MTL.");
    }

    virtual const char* className() const
    {
        return "[osgVerse] Common mesh format reader";
    }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        std::ifstream in(fileName, std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->getDatabasePathList().push_front(osgDB::getFilePath(fileName));
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(fileName));
        
        ReadResult rr = readNode(in, lOptions.get());
        lOptions->getDatabasePathList().pop_front(); return rr;
    }

    virtual ReadResult readNode(std::istream& fin, const Options* options) const
    {
        std::string filename, dir("."), ext("obj");
        if (options)
        {
            if (!options->getDatabasePathList().empty())
                dir = options->getDatabasePathList().front();
            filename = options->getPluginStringData("STREAM_FILENAME");
            ext = osgDB::getLowerCaseFileExtension(filename);
        }

        if (ext == "ply") return readMeshScenePLY(fin, dir, options);
        else if (ext == "stl") return readSceneSTL(fin, dir, options);
        else if (ext == "off") return readSceneOFF(fin, dir, options);
        else return readSceneOBJ(fin, dir, options);
    }

    virtual WriteResult writeNode(const osg::Node& node, const std::string& path, const osgDB::Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return WriteResult::FILE_NOT_HANDLED;

        std::ofstream out(fileName, std::ios::out | std::ios::binary);
        if (!out) return WriteResult::FILE_NOT_HANDLED;

        osg::ref_ptr<Options> localOptions = NULL;
        if (options) localOptions = options->cloneOptions();
        else localOptions = new osgDB::Options();

        localOptions->setPluginStringData("simple_name", osgDB::getStrippedName(fileName));
        localOptions->setPluginStringData("prefix", osgDB::getFilePath(fileName));
        localOptions->setPluginStringData("extension", ext);
        return writeNode(node, out, localOptions.get());
    }

    virtual WriteResult writeNode(const osg::Node& node, std::ostream& fout, const osgDB::Options* options) const
    {
        std::string file = "output", dir, ext; bool success = false;
        if (options)
        {
            file = options->getPluginStringData("simple_name");
            ext = options->getPluginStringData("extension");
            dir = options->getPluginStringData("Directory");
            if (dir.empty()) dir = options->getPluginStringData("prefix");
        }

        if (dir.empty() && options && !options->getDatabasePathList().empty())
            dir = options->getDatabasePathList().front();
        if (dir.empty()) dir = ".";

        if (ext == "ply") success = writeMeshScenePLY(node, fout, options);
        else if (ext != "obj") { return WriteResult::NOT_IMPLEMENTED; }
        else success = writeSceneOBJ(node, fout, dir, file + ".mtl", options);
        return success ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_mesh");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getFileExtension(fileName);
        }
        return fileName;
    }

    osg::Node* readSceneOFF(std::istream& fin, const std::string& dir, const Options* options) const
    {
        std::string line;
        while (std::getline(fin, line))
        {
            line = trim(line); if (line.empty() || line[0] == '#') continue;
            break;  // find OFF header line
        }

        if (line.substr(0, 3) != "OFF")
        {
            OSG_NOTICE << "[ReaderWriterMesh] Not a valid OFF file" << std::endl;
            return NULL;
        }

        size_t numVertices = 0, numFaces = 0, numEdges = 0, vcount = 0, fcount = 0;
        while (std::getline(fin, line))
        {
            line = trim(line); if (line.empty() || line[0] == '#') continue;
            std::istringstream iss(line); iss >> numVertices >> numFaces >> numEdges; break;
        }

        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
        vertices->reserve(numVertices);
        while (vcount < numVertices && std::getline(fin, line))
        {
            float x = 0.0f, y = 0.0f, z = 0.0f; line = trim(line);
            if (line.empty() || line[0] == '#') continue;

            std::istringstream iss(line);
            if (iss >> x >> y >> z) { vertices->push_back(osg::Vec3(x, y, z)); ++vcount; }
        }

        osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
        indices->reserve(numFaces * 3);
        while (fcount < numFaces && std::getline(fin, line))
        {
            line = trim(line); if (line.empty() || line[0] == '#') continue;
            std::istringstream iss(line); int n = 0, idx = 0; iss >> n;

            std::vector<unsigned int> faceIndices; faceIndices.reserve(n);
            for (int i = 0; i < n; ++i) { iss >> idx; faceIndices.push_back(idx); }

            if (n >= 3)
            {
                for (int i = 1; i < n - 1; ++i)
                {
                    indices->push_back(faceIndices[0]);
                    indices->push_back(faceIndices[i]);
                    indices->push_back(faceIndices[i + 1]);
                }
            }
            ++fcount;
        }

        osg::ref_ptr<osg::Geometry> geom = osgVerse::createGeometry(
            vertices.get(), NULL, osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f), indices.get());
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get()); return geode.release();
    }

    osg::Node* readSceneSTL(std::istream& fin, const std::string& dir, const Options* options) const
    {
        char header[6] = {0}; fin.read(header, 5);
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;

        if (std::strncmp(header, "solid", 5) == 0)
        {   // ASCII
            std::string line, keyword;
            osg::Vec3 currentNormal(0.0f, 0.0f, 1.0f);
            while (std::getline(fin, line))
            {
                line = trim(line); if (line.empty()) continue;
                std::istringstream iss(line); iss >> keyword;

                float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                if (keyword == "facet")
                {
                    std::string normalStr; iss >> normalStr >> nx >> ny >> nz;
                    if (normalStr == "normal") currentNormal.set(nx, ny, nz);
                }
                else if (keyword == "vertex")
                {
                    iss >> nx >> ny >> nz;
                    va->push_back(osg::Vec3(nx, ny, nz));
                    na->push_back(currentNormal);
                }
                // Ignored "outer loop", "endloop", "endfacet", "solid", "endsolid"
            }
        }
        else
        {   // BINARY
            uint32_t numTriangles; fin.seekg(80, std::ios::beg);
            fin.read((char*)(&numTriangles), sizeof(numTriangles));
            for (uint32_t i = 0; i < numTriangles; ++i)
            {
                float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                fin.read(reinterpret_cast<char*>(&nx), sizeof(float));
                fin.read(reinterpret_cast<char*>(&ny), sizeof(float));
                fin.read(reinterpret_cast<char*>(&nz), sizeof(float));
                osg::Vec3 normal(nx, ny, nz);

                for (int j = 0; j < 3; ++j)
                {
                    fin.read(reinterpret_cast<char*>(&nx), sizeof(float));
                    fin.read(reinterpret_cast<char*>(&ny), sizeof(float));
                    fin.read(reinterpret_cast<char*>(&nz), sizeof(float));
                    va->push_back(osg::Vec3(nx, ny, nz)); na->push_back(normal);
                }
                uint16_t attributeByteCount = 0;
                fin.read((char*)(&attributeByteCount), sizeof(uint16_t));
            }
        }

        if (va->empty()) { OSG_NOTICE << "[ReaderWriterMesh] No data in STL file" << std::endl; return NULL; }
        osg::ref_ptr<osg::Geometry> geom = osgVerse::createGeometry(
            va.get(), na.get(), osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f), new osg::DrawArrays(GL_TRIANGLES, 0, va->size()));
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get()); return geode.release();
        return NULL;
    }

    bool writeSceneOBJ(const osg::Node& node, std::ostream& fout, const std::string& dir,
                       const std::string& mtlFile, const Options* options) const
    {
        osgVerse::MeshCollector mc; mc.setWeldingVertices(true); mc.setUseGlobalVertices(true);
        osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
        mt->setMatrix(osg::Matrix::rotate(-osg::PI_2, osg::X_AXIS));  // change to OBJ coordinates
        mt->addChild(const_cast<osg::Node*>(&node)); mt->accept(mc);
        if (mc.getVertices().empty() || mc.getTriangles().empty()) return false;

        std::vector<osg::ref_ptr<osg::Geometry>> outputs = mc.output(true);
        if (outputs.empty()) return false;

        osg::Geometry* geom = outputs.front().get(); std::vector<unsigned int> indices;
        const osg::Vec3Array* va = dynamic_cast<const osg::Vec3Array*>(geom->getVertexArray());
        const osg::Vec3Array* na = dynamic_cast<const osg::Vec3Array*>(geom->getNormalArray());
        const osg::Vec2Array* ta = dynamic_cast<const osg::Vec2Array*>(geom->getTexCoordArray(0));
        bool hasN = na && na->size() == va->size(), hasUV = ta && ta->size() == va->size();

        osg::DrawElementsUInt* de = dynamic_cast<osg::DrawElementsUInt*>(geom->getPrimitiveSet(0));
        if (!de)
        {
            osg::DrawElementsUShort* de2 = dynamic_cast<osg::DrawElementsUShort*>(geom->getPrimitiveSet(0));
            if (de2) indices.assign(de2->begin(), de2->end()); else return false;
        }
        else indices.assign(de->begin(), de->end());

        std::string mtlName = "default";
        if (!node.getName().empty()) mtlName = node.getName() + "_mtl";
        fout << "# osgVerse OBJ Mesh Writer\n";
        if (geom->getStateSet()) fout << "mtllib " << mtlFile << "\n";
        fout << "usemtl " << mtlName << "\n\n";

        for (size_t i = 0; i < va->size(); ++i)
            fout << "v " << (*va)[i].x() << ' ' << (*va)[i].y() << ' ' << (*va)[i].z() << '\n';
        if (hasUV) for (size_t i = 0; i < ta->size(); ++i)
            fout << "vt " << (*ta)[i].x() << ' ' << (*ta)[i].y() << '\n';
        if (hasN) for (size_t i = 0; i < na->size(); ++i)
            fout << "vn " << (*na)[i].x() << ' ' << (*na)[i].y() << ' ' << (*na)[i].z() << '\n';
        
        fout << '\n';
        for (size_t i = 0; i < indices.size(); i += 3)
        {
            unsigned int i0 = indices[i] + 1, i1 = indices[i + 1] + 1, i2 = indices[i + 2] + 1;
            if (hasUV && hasN)
                fout << "f " << i0 << '/' << i0 << '/' << i0 << ' '
                     << i1 << '/' << i1 << '/' << i1 << ' ' << i2 << '/' << i2 << '/' << i2 << '\n';
            else if (hasUV)
                fout << "f " << i0 << '/' << i0 << ' ' << i1 << '/' << i1 << ' ' << i2 << '/' << i2 << '\n';
            else if (hasN)
                fout << "f " << i0 << "//" << i0 << ' ' << i1 << "//" << i1 << ' ' << i2 << "//" << i2 << '\n';
            else
                fout << "f " << i0 << ' ' << i1 << ' ' << i2 << '\n';
        }
        if (geom->getStateSet())
            writeMaterialOBJ(*(geom->getStateSet()), dir, mtlFile, mtlName, options);
        return true;
    }

    void writeMaterialOBJ(osg::StateSet& ss, const std::string& dir, const std::string& mtlFile,
                          const std::string& mtlName, const Options* options) const
    {
        std::string imageHint = (options) ? options->getPluginStringData("WriteImageHint") : "";
        std::ofstream fout(dir + "/" + mtlFile); if (!fout) return;

        osg::Material* mat = dynamic_cast<osg::Material*>(ss.getAttribute(osg::StateAttribute::MATERIAL));
        fout << "# osgVerse OBJ Material Writer\n";
        fout << "newmtl " << mtlName << "\n";
        if (mat)
        {
            osg::Vec4 diffuse = mat->getDiffuse(osg::Material::FRONT), ambient = mat->getAmbient(osg::Material::FRONT);
            osg::Vec4 specular = mat->getSpecular(osg::Material::FRONT), emission = mat->getEmission(osg::Material::FRONT);
            fout << "Kd " << diffuse.r()  << ' ' << diffuse.g()  << ' ' << diffuse.b()  << "\n";
            fout << "Ka " << ambient.r()  << ' ' << ambient.g()  << ' ' << ambient.b()  << "\n";
            fout << "Ks " << specular.r() << ' ' << specular.g() << ' ' << specular.b() << "\n";
            fout << "Ns " << mat->getShininess(osg::Material::FRONT) << "\n" << "d "  << diffuse.a() << "\n";
            fout << "illum " << (emission.a() > 0.5f ? emission.r() : 1.0) << "\n";
        }

        for (unsigned unit = 0; unit < 8; ++unit)
        {
            const osg::Texture2D* tex = dynamic_cast<const osg::Texture2D*>(
                ss.getTextureAttribute(unit, osg::StateAttribute::TEXTURE));
            if (!tex || !tex->getImage()) continue;

            std::string fn = osgDB::getSimpleFileName(tex->getImage()->getFileName());
            std::string D = dir.empty() ? "" : (dir + "/"); if (fn.empty()) continue;
            if (imageHint == "WriteToDisk") osgDB::writeImageFile(*(tex->getImage()), D + fn);

            switch (unit)
            {
                case 0: fout << "map_Kd " << fn << "\n"; break;  // base color
                case 1: fout << "map_Bump " << fn << "\n"; break;  // normal
                case 2: fout << "map_Ks " << fn << "\n"; break;  // specular
                case 3: fout << "map_ORM " << fn << "\n"; break;  // ORM
                case 4: fout << "map_Ka " << fn << "\n"; break;  // ambient
                case 5: fout << "map_Ke " << fn << "\n"; break;  // emissive
                default: break;
            }
        }
    }

    osg::Node* readSceneOBJ(std::istream& fin, const std::string& dir, const Options* options) const
    {
        tinyobj::attrib_t attrib;
        std::vector<tinyobj::shape_t> shapes;
        std::vector<tinyobj::material_t> materials;
        std::string warn, err;

        tinyobj::MaterialFileReader mtlReader(dir);
        bool ret = tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err,
                                    &fin, &mtlReader, true);
        if (!err.empty()) OSG_WARN << "[ReaderWriterMesh] read OBJ failed: " << err << "\n";
        if (!warn.empty()) OSG_NOTICE << "[ReaderWriterMesh] read OBJ warning: " << warn << "\n";
        if (!ret) return NULL; else if (shapes.empty()) return new osg::Node;

        std::unordered_map<int, osg::ref_ptr<osg::StateSet>> matCache;
        std::unordered_map<int, osg::ref_ptr<osg::Geode>> matGeodes;
        for (size_t i = 0; i < materials.size(); ++i)
            matCache[static_cast<int>(i)] = createMaterialOBJ(materials[i], dir);

        osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform;
        for (int i = 0, matID = 0; i < (int)shapes.size(); ++i)
        {
            osg::ref_ptr<osg::Geometry> geom = createShapeOBJ(attrib, shapes[i], matID);
            osg::ref_ptr<osg::StateSet> ss = (matID >= 0 && matCache.count(matID))
                                            ? matCache[matID] : NULL;
            if (!geom) continue; else if (ss.valid()) geom->setStateSet(ss.get());

            if (!matGeodes.count(matID)) matGeodes[matID] = new osg::Geode;
            matGeodes[matID]->addDrawable(geom.get());
        }

        for (std::unordered_map<int, osg::ref_ptr<osg::Geode>>::iterator it = matGeodes.begin();
             it != matGeodes.end(); ++it) root->addChild(it->second.get());
        root->setMatrix(osg::Matrix::rotate(osg::PI_2, osg::X_AXIS));
        return root.release();
    }

    osg::Geometry* createShapeOBJ(const tinyobj::attrib_t& attrib,
                                  const tinyobj::shape_t& shape, int& matID) const
    {
        osg::Vec3Array* vertices = new osg::Vec3Array;
        osg::Vec3Array* normals = new osg::Vec3Array;
        osg::Vec2Array* texcoords = new osg::Vec2Array;
        bool hasNormals = !attrib.normals.empty();
        bool hasTexcoords = !attrib.texcoords.empty();
        for (const auto& idx : shape.mesh.indices)
        {
            osg::Vec3 v(attrib.vertices[3 * idx.vertex_index + 0],
                        attrib.vertices[3 * idx.vertex_index + 1],
                        attrib.vertices[3 * idx.vertex_index + 2]);
            vertices->push_back(v);

            if (hasNormals && idx.normal_index >= 0)
            {
                osg::Vec3 n(attrib.normals[3 * idx.normal_index + 0],
                            attrib.normals[3 * idx.normal_index + 1],
                            attrib.normals[3 * idx.normal_index + 2]);
                normals->push_back(n);
            }
            else
                normals->push_back(osg::Vec3(0.0f, 0.0f, 1.0f));

            if (hasTexcoords && idx.texcoord_index >= 0)
            {
                texcoords->push_back(osg::Vec2(
                    attrib.texcoords[2 * idx.texcoord_index + 0],
                    attrib.texcoords[2 * idx.texcoord_index + 1]));
            }
            else
                texcoords->push_back(osg::Vec2(0.0f, 0.0f));
        }
        
        osg::DrawArrays* p = new osg::DrawArrays(GL_TRIANGLES, 0, vertices->size());
        if (!shape.mesh.material_ids.empty()) matID = shape.mesh.material_ids[0];
        if (hasTexcoords) return osgVerse::createGeometry(vertices, normals, texcoords, p, !hasNormals);
        else return osgVerse::createGeometry(vertices, normals, osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f), p, !hasNormals);
    }

    osg::StateSet* createMaterialOBJ(const tinyobj::material_t& mat, const std::string& dir) const
    {
        osg::ref_ptr<osg::Material> material = new osg::Material;
        material->setAmbient(osg::Material::FRONT_AND_BACK,
                             osg::Vec4(mat.ambient[0], mat.ambient[1], mat.ambient[2], 1.0f));
        material->setDiffuse(osg::Material::FRONT_AND_BACK,
                             osg::Vec4(mat.diffuse[0], mat.diffuse[1], mat.diffuse[2], 1.0f));
        material->setSpecular(osg::Material::FRONT_AND_BACK,
                              osg::Vec4(mat.specular[0], mat.specular[1], mat.specular[2], 1.0f));
        material->setShininess(osg::Material::FRONT_AND_BACK, mat.shininess);

        osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
        ss->setAttributeAndModes(material.get(), osg::StateAttribute::ON);
        if (mat.dissolve < 1.0f)
        {
            ss->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
            ss->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
            material->setDiffuse(osg::Material::FRONT_AND_BACK,
                                 osg::Vec4(mat.diffuse[0], mat.diffuse[1], mat.diffuse[2], mat.dissolve));
        }

        // FIXME: handle PBR settings and O-R-M texture combination
        osg::Texture* tex = NULL;
        if (!mat.diffuse_texname.empty() && (tex = createTexture2D(mat.diffuse_texname, dir)) != NULL)
            ss->setTextureAttributeAndModes(0, tex);
        if (!mat.bump_texname.empty() && (tex = createTexture2D(mat.bump_texname, dir)) != NULL)
            ss->setTextureAttributeAndModes(1, tex);
        if (!mat.specular_texname.empty() && (tex = createTexture2D(mat.specular_texname, dir)) != NULL)
            ss->setTextureAttributeAndModes(2, tex);
        if (!mat.specular_highlight_texname.empty() && (tex = createTexture2D(mat.specular_highlight_texname, dir)) != NULL)
            ss->setTextureAttributeAndModes(3, tex);
        if (!mat.reflection_texname.empty() && (tex = createTexture2D(mat.reflection_texname, dir)) != NULL)
            ss->setTextureAttributeAndModes(6, tex);
        return ss.release();
    }

    static std::string normalizeTexturePath(const std::string& path)
    {
        std::string result = trim(path);
        if (result.size() > 1 && (result.front() == '"' || result.front() == '\''))
            result = result.substr(1, result.size() - 2);
        for (size_t i = 0; i < result.size(); ++i)
        {
            // MTL files authored on Windows commonly use backslashes, which are literal
            // filename characters on Linux/macOS and make the texture lookup fail.
            if (result[i] == '\\') result[i] = '/';
        }
        while (result.find("./") == 0) result = result.substr(2);
        return result;
    }

    osg::Texture* createTexture2D(const std::string& file, const std::string& dir) const
    {
        std::string normalized = normalizeTexturePath(file);
        std::string baseDir = normalizeTexturePath(dir);
        std::vector<std::string> candidates;
        if (!normalized.empty() && (normalized[0] == '/' ||
            (normalized.size() > 1 && normalized[1] == ':')))
            candidates.push_back(normalized);
        if (!baseDir.empty())
            candidates.push_back(baseDir + "/" + normalized);
        candidates.push_back(normalized);

        std::string tried;
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            const std::string& texPath = candidates[i];
            if (!tried.empty()) tried += ", ";
            tried += texPath;
            if (!osgDB::fileExists(texPath)) continue;

            osg::ref_ptr<osg::Image> image = osgDB::readImageFile(texPath);
            if (image.valid())
            {
                osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(image.get());
                tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
                tex->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
                return tex.release();
            }
        }
        OSG_NOTICE << "[ReaderWriterMesh] failed to load texture: " << file
                   << " (tried: " << tried << ")" << std::endl;
        return NULL;
    }

    static std::string trim(const std::string& str)
    {
        if (!str.size()) return str;
        std::string::size_type first = str.find_first_not_of(" \t");
        std::string::size_type last = str.find_last_not_of("  \t\r\n");
        if ((first == str.npos) || (last == str.npos)) return std::string("");
        return str.substr(first, last - first + 1);
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_mesh, ReaderWriterMesh)
