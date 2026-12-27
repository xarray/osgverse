/* unity_plugin_test.cpp -- headless regression test for plugins/osgdb_unity:
   synthetic .unitypackage (gzip tar) and extracted Unity project fixtures covering
   scene hierarchy, Unity->OSG transform conversion, builtin primitive meshes,
   Standard material/texture slots, TextureImporter meta hints, PrefabInstance
   modifications and plugin options. No GL context is required. */
#include <osg/Geode>
#include <osg/Version>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Material>
#include <osg/MatrixTransform>
#include <osg/NodeVisitor>
#include <osg/StateSet>
#include <osg/Texture>
#include <osg/ValueObject>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <zlib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <pipeline/Global.h>
#include <pipeline/LightDrawable.h>
#include <readerwriter/Utilities.h>

using namespace osgVerse;

static const char* kSceneGuid = "11111111111111111111111111111111";
static const char* kMatGuid = "22222222222222222222222222222222";
static const char* kTexGuid = "33333333333333333333333333333333";
static const char* kPrefabGuid = "44444444444444444444444444444444";

static bool nearValue(float a, float b, float eps = 1e-3f)
{ return std::fabs(a - b) <= eps; }

static bool nearVec3(const osg::Vec3d& a, const osg::Vec3d& b, float eps = 1e-3f)
{ return nearValue((float)a[0], (float)b[0], eps) && nearValue((float)a[1], (float)b[1], eps) &&
         nearValue((float)a[2], (float)b[2], eps); }

static bool nearColor(const osg::Vec4& a, const osg::Vec4& b, float eps = 0.01f)
{ return nearValue(a[0], b[0], eps) && nearValue(a[1], b[1], eps) &&
         nearValue(a[2], b[2], eps) && nearValue(a[3], b[3], eps); }

static bool writeText(const std::string& file, const std::string& text)
{
    std::ofstream out(file.c_str(), std::ios::binary);
    if (!out.good()) return false;
    out.write(text.data(), (std::streamsize)text.size());
    return out.good();
}

static std::string loadFileBytes(const std::string& file)
{
    std::ifstream in(file.c_str(), std::ios::binary);
    if (!in.good()) return std::string();
    std::ostringstream oss; oss << in.rdbuf();
    return oss.str();
}

static osg::Node* findNodeByName(osg::Node* node, const std::string& name)
{
    if (!node) return NULL;
    if (node->getName() == name) return node;
    osg::Group* group = node->asGroup();
    if (!group) return NULL;
    for (unsigned int i = 0; i < group->getNumChildren(); ++i)
    {
        if (osg::Node* result = findNodeByName(group->getChild(i), name)) return result;
    }
    return NULL;
}

struct GeometryCollector : public osg::NodeVisitor
{
    GeometryCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}
    virtual void apply(osg::Geode& geode)
    {
        for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
        {
            osg::Geometry* geom = geode.getDrawable(i)->asGeometry();
            if (geom) geometries.push_back(geom);
        }
        traverse(geode);
    }
    std::vector<osg::Geometry*> geometries;
};

static osg::Geometry* firstGeometry(osg::Node* node)
{
    GeometryCollector collector;
    if (node) node->accept(collector);
    return collector.geometries.empty() ? NULL : collector.geometries.front();
}

static osg::Material* materialOf(osg::Geometry* geom)
{
    if (!geom || !geom->getStateSet()) return NULL;
    return dynamic_cast<osg::Material*>(
        geom->getStateSet()->getAttribute(osg::StateAttribute::MATERIAL));
}

static osg::Texture* textureOf(osg::Geometry* geom, int unit)
{
    if (!geom || !geom->getStateSet()) return NULL;
    return dynamic_cast<osg::Texture*>(
        geom->getStateSet()->getTextureAttribute(unit, osg::StateAttribute::TEXTURE));
}

static std::string sceneYaml()
{
    std::ostringstream oss;
    oss << "--- !u!1 &101\n"
        << "GameObject:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_Name: Root\n"
        << "  m_IsActive: 1\n"
        << "  m_Component:\n"
        << "  - component: {fileID: 100}\n"
        << "  - component: {fileID: 103}\n"
        << "--- !u!4 &100\n"
        << "Transform:\n"
        << "  m_GameObject: {fileID: 101}\n"
        << "  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
        << "  m_LocalPosition: {x: 1, y: 2, z: 3}\n"
        << "  m_LocalScale: {x: 1, y: 1, z: 1}\n"
        << "  m_Children:\n"
        << "  - {fileID: 200}\n"
        << "  m_Father: {fileID: 0}\n"
        << "  m_RootOrder: 0\n"
        << "--- !u!20 &103\n"
        << "Camera:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_GameObject: {fileID: 101}\n"
        << "  m_Enabled: 1\n"
        << "  field of view: 45\n"
        << "  near clip plane: 0.1\n"
        << "  far clip plane: 500\n"
        << "--- !u!1 &201\n"
        << "GameObject:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_Name: CubeA\n"
        << "  m_IsActive: 1\n"
        << "  m_Component:\n"
        << "  - component: {fileID: 200}\n"
        << "  - component: {fileID: 202}\n"
        << "  - component: {fileID: 203}\n"
        << "--- !u!4 &200\n"
        << "Transform:\n"
        << "  m_GameObject: {fileID: 201}\n"
        << "  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
        << "  m_LocalPosition: {x: 0, y: 1, z: 0}\n"
        << "  m_LocalScale: {x: 2, y: 2, z: 2}\n"
        << "  m_Children: []\n"
        << "  m_Father: {fileID: 100}\n"
        << "  m_RootOrder: 0\n"
        << "--- !u!33 &202\n"
        << "MeshFilter:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_GameObject: {fileID: 201}\n"
        << "  m_Mesh: {fileID: 10202, guid: 0000000000000000e000000000000000, type: 0}\n"
        << "--- !u!23 &203\n"
        << "MeshRenderer:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_GameObject: {fileID: 201}\n"
        << "  m_Enabled: 1\n"
        << "  m_Materials:\n"
        << "  - {fileID: 2100000, guid: \"" << kMatGuid << "\",\n"
        << "    type: 2}\n"
        << "--- !u!1 &301\n"
        << "GameObject:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_Name: Sun\n"
        << "  m_IsActive: 1\n"
        << "  m_Component:\n"
        << "  - component: {fileID: 300}\n"
        << "  - component: {fileID: 302}\n"
        << "--- !u!4 &300\n"
        << "Transform:\n"
        << "  m_GameObject: {fileID: 301}\n"
        << "  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
        << "  m_LocalPosition: {x: 0, y: 3, z: 0}\n"
        << "  m_LocalScale: {x: 1, y: 1, z: 1}\n"
        << "  m_Children: []\n"
        << "  m_Father: {fileID: 0}\n"
        << "  m_RootOrder: 2\n"
        << "--- !u!108 &302\n"
        << "Light:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_GameObject: {fileID: 301}\n"
        << "  m_Enabled: 1\n"
        << "  m_Type: 1\n"
        << "  m_Color: {r: 1, g: 0.9, b: 0.8, a: 1}\n"
        << "  m_Intensity: 0.5\n"
        << "  m_Range: 10\n"
        << "  m_SpotAngle: 30\n"
        << "--- !u!1001 &300000\n"
        << "PrefabInstance:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  serializedVersion: 2\n"
        << "  m_Modification:\n"
        << "    m_TransformParent: {fileID: 0}\n"
        << "    m_Modifications:\n"
        << "    - target: {fileID: 401, guid: " << kPrefabGuid << ", type: 3}\n"
        << "      propertyPath: m_Name\n"
        << "      value: RenamedBox\n"
        << "      objectReference: {fileID: 0}\n"
        << "    - target: {fileID: 400, guid: " << kPrefabGuid << ", type: 3}\n"
        << "      propertyPath: m_LocalPosition.x\n"
        << "      value: 10\n"
        << "      objectReference: {fileID: 0}\n"
        << "    - target: {fileID: 400, guid: " << kPrefabGuid << ", type: 3}\n"
        << "      propertyPath: m_LocalPosition.y\n"
        << "      value: 4\n"
        << "      objectReference: {fileID: 0}\n"
        << "    - target: {fileID: 400, guid: " << kPrefabGuid << ", type: 3}\n"
        << "      propertyPath: m_LocalPosition.z\n"
        << "      value: 0\n"
        << "      objectReference: {fileID: 0}\n"
        << "    - target: {fileID: 403, guid: " << kPrefabGuid << ",\n"
        << "        type: 3}\n"
        << "      propertyPath: m_Materials.Array.data[0]\n"
        << "      value: \n"
        << "      objectReference: {fileID: 2100000, guid: " << kMatGuid << ",\n"
        << "        type: 2}\n"
        << "  m_SourcePrefab: {fileID: 100100000, guid: " << kPrefabGuid << ", type: 3}\n";
    return oss.str();
}

static std::string prefabYaml()
{
    std::ostringstream oss;
    oss << "--- !u!1 &401\n"
        << "GameObject:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_Name: PrefabRoot\n"
        << "  m_IsActive: 1\n"
        << "  m_Component:\n"
        << "  - component: {fileID: 400}\n"
        << "  - component: {fileID: 402}\n"
        << "  - component: {fileID: 403}\n"
        << "--- !u!4 &400\n"
        << "Transform:\n"
        << "  m_GameObject: {fileID: 401}\n"
        << "  m_LocalRotation: {x: 0, y: 0, z: 0, w: 1}\n"
        << "  m_LocalPosition: {x: 0, y: 0, z: 0}\n"
        << "  m_LocalScale: {x: 1, y: 1, z: 1}\n"
        << "  m_Children: []\n"
        << "  m_Father: {fileID: 0}\n"
        << "  m_RootOrder: 0\n"
        << "--- !u!33 &402\n"
        << "MeshFilter:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_GameObject: {fileID: 401}\n"
        << "  m_Mesh: {fileID: 10207, guid: 0000000000000000e000000000000000, type: 0}\n"
        << "--- !u!23 &403\n"
        << "MeshRenderer:\n"
        << "  m_ObjectHideFlags: 0\n"
        << "  m_GameObject: {fileID: 401}\n"
        << "  m_Enabled: 1\n"
        << "  m_Materials:\n"
        << "  - {fileID: 10303, guid: 0000000000000000f000000000000000, type: 0}\n";
    return oss.str();
}

static std::string materialYaml()
{
    std::ostringstream oss;
    oss << "--- !u!21 &2100000\n"
        << "Material:\n"
        << "  serializedVersion: 8\n"
        << "  m_Name: MatTest\n"
        << "  m_Shader: {fileID: 46, guid: 0000000000000000f000000000000000, type: 0}\n"
        << "  m_ShaderKeywords: \n"
        << "  m_SavedProperties:\n"
        << "    serializedVersion: 3\n"
        << "    m_TexEnvs:\n"
        << "    - _MainTex:\n"
        << "        m_Texture: {fileID: 2800000, guid: " << kTexGuid << ", type: 3}\n"
        << "        m_Scale: {x: 1, y: 1}\n"
        << "        m_Offset: {x: 0, y: 0}\n"
        << "    - _BumpMap:\n"
        << "        m_Texture: {fileID: 0}\n"
        << "        m_Scale: {x: 1, y: 1}\n"
        << "        m_Offset: {x: 0, y: 0}\n"
        << "    m_Floats:\n"
        << "    - _Metallic: 0.25\n"
        << "    - _Glossiness: 0.75\n"
        << "    - _Mode: 0\n"
        << "    m_Colors:\n"
        << "    - _Color: {r: 0.5, g: 0.25, b: 0.125, a: 1}\n"
        << "    - _EmissionColor: {r: 0, g: 0, b: 0, a: 1}\n";
    return oss.str();
}

static std::string materialMeta()
{
    std::ostringstream oss;
    oss << "fileFormatVersion: 2\n"
        << "guid: " << kMatGuid << "\n"
        << "NativeFormatImporter:\n"
        << "  externalObjects: {}\n"
        << "  mainObjectFileID: 2100000\n"
        << "  userData: \n"
        << "  assetBundleName: \n"
        << "  assetBundleVariant: \n";
    return oss.str();
}

static std::string textureMeta()
{
    std::ostringstream oss;
    oss << "fileFormatVersion: 2\n"
        << "guid: " << kTexGuid << "\n"
        << "TextureImporter:\n"
        << "  internalIDToNameTable: []\n"
        << "  serializedVersion: 12\n"
        << "  wrapU: 1\n"
        << "  wrapV: 2\n"
        << "  filterMode: 0\n";
    return oss.str();
}

static std::string genericMeta(const char* guid)
{
    std::ostringstream oss;
    oss << "fileFormatVersion: 2\n"
        << "guid: " << guid << "\n"
        << "DefaultImporter:\n"
        << "  externalObjects: {}\n"
        << "  userData: \n"
        << "  assetBundleName: \n"
        << "  assetBundleVariant: \n";
    return oss.str();
}

static void tarField(unsigned char* block, size_t offset, size_t length, const std::string& text)
{
    std::memset(block + offset, 0, length);
    std::memcpy(block + offset, text.data(), std::min(length, text.size()));
}

static void appendTarEntry(std::vector<unsigned char>& tar, const std::string& name,
                           const std::string& data)
{
    unsigned char header[512];
    std::memset(header, 0, sizeof(header));
    tarField(header, 0, 100, name);
    tarField(header, 100, 8, "0000644");
    tarField(header, 108, 8, "0000000");
    tarField(header, 116, 8, "0000000");
    char sizeText[16];
    std::snprintf(sizeText, sizeof(sizeText), "%011llo", (unsigned long long)data.size());
    tarField(header, 124, 12, sizeText);
    tarField(header, 136, 12, "00000000000");
    std::memset(header + 148, ' ', 8);
    header[156] = '0';
    tarField(header, 257, 6, "ustar");
    tarField(header, 263, 2, "00");
    unsigned int checksum = 0;
    for (size_t i = 0; i < 512; ++i) checksum += header[i];
    char checksumText[16];
    std::snprintf(checksumText, sizeof(checksumText), "%06o", checksum);
    tarField(header, 148, 7, checksumText);
    header[155] = ' ';
    tar.insert(tar.end(), header, header + 512);
    tar.insert(tar.end(), data.begin(), data.end());
    size_t padding = (512 - (data.size() % 512)) % 512;
    tar.insert(tar.end(), padding, 0);
}

static void appendPackageAsset(std::vector<unsigned char>& tar, const std::string& guid,
                               const std::string& pathname, const std::string& asset,
                               const std::string& meta)
{
    // Real exported packages may carry a trailing newline and junk bytes after the path
    appendTarEntry(tar, guid + "/pathname", pathname + "\n00");
    appendTarEntry(tar, guid + "/asset", asset);
    if (!meta.empty()) appendTarEntry(tar, guid + "/asset.meta", meta);
}

static bool writeGzipFile(const std::string& file, const std::string& data)
{
    gzFile gz = gzopen(file.c_str(), "wb");
    if (!gz) return false;
    int written = gzwrite(gz, data.data(), (unsigned int)data.size());
    int closed = gzclose(gz);
    return written == (int)data.size() && closed == Z_OK;
}

static bool writeProjectFixture(const std::string& projectRoot, const std::string& texBytes,
                                std::vector<std::string>& errors)
{
    const std::string assets = projectRoot + "/Assets";
    const std::string dirs[] = {
        assets + "/Scenes", assets + "/Materials", assets + "/Textures", assets + "/Prefabs"
    };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i)
        if (!Test::makeDirectories(dirs[i])) errors.push_back("mkdir " + dirs[i]);

    if (!writeText(assets + "/Scenes/Main.unity", sceneYaml()))
        errors.push_back("write Main.unity");
    if (!writeText(assets + "/Scenes/Main.unity.meta", genericMeta(kSceneGuid)))
        errors.push_back("write Main.unity.meta");
    if (!writeText(assets + "/Materials/MatTest.mat", materialYaml()))
        errors.push_back("write MatTest.mat");
    if (!writeText(assets + "/Materials/MatTest.mat.meta", materialMeta()))
        errors.push_back("write MatTest.mat.meta");
    if (!writeText(assets + "/Textures/tex.png", texBytes))
        errors.push_back("write tex.png");
    if (!writeText(assets + "/Textures/tex.png.meta", textureMeta()))
        errors.push_back("write tex.png.meta");
    if (!writeText(assets + "/Prefabs/Box.prefab", prefabYaml()))
        errors.push_back("write Box.prefab");
    if (!writeText(assets + "/Prefabs/Box.prefab.meta", genericMeta(kPrefabGuid)))
        errors.push_back("write Box.prefab.meta");
    return errors.empty();
}

static bool writePackageFixture(const std::string& packageFile, const std::string& texBytes)
{
    std::vector<unsigned char> tar;
    appendPackageAsset(tar, kSceneGuid, "Assets/Scenes/Main.unity", sceneYaml(),
                       genericMeta(kSceneGuid));
    appendPackageAsset(tar, kMatGuid, "Assets/Materials/MatTest.mat", materialYaml(),
                       materialMeta());
    appendPackageAsset(tar, kTexGuid, "Assets/Textures/tex.png", texBytes, textureMeta());
    appendPackageAsset(tar, kPrefabGuid, "Assets/Prefabs/Box.prefab", prefabYaml(),
                       genericMeta(kPrefabGuid));
    tar.insert(tar.end(), 1024, 0);
    return writeGzipFile(packageFile, std::string((const char*)&tar[0], tar.size()));
}

static void checkMaterialAndTexture(Test::Context& ctx, osg::Geometry* geom,
                                    const std::string& prefix)
{
    osg::Material* mtl = materialOf(geom);
    ctx.check(mtl != NULL, prefix + ": geometry has an osg::Material");
    if (mtl)
    {
        ctx.check(nearColor(mtl->getDiffuse(osg::Material::FRONT_AND_BACK),
                            osg::Vec4(0.5f, 0.25f, 0.125f, 1.0f)),
                  prefix + ": material diffuse matches _Color");
    }

    osg::Texture* mainTex = textureOf(geom, 0);
    ctx.check(mainTex != NULL && mainTex->getNumImages() > 0,
              prefix + ": slot 0 has the Unity main texture");
    if (mainTex && mainTex->getNumImages() > 0)
    {
        osg::Image* image = mainTex->getImage(0);
        ctx.check(image && image->s() == 2 && image->t() == 2,
                  prefix + ": decoded texture size is 2x2");
        ctx.check(image && image->getFileName() == "Assets/Textures/tex.png",
                  prefix + ": texture image keeps the real asset file name");
        ctx.check(mainTex->getWrap(osg::Texture::WRAP_S) == osg::Texture::CLAMP_TO_EDGE,
                  prefix + ": TextureImporter wrapU=Clamp is applied");
        ctx.check(mainTex->getWrap(osg::Texture::WRAP_T) == osg::Texture::MIRROR,
                  prefix + ": TextureImporter wrapV=Mirror is applied");
        ctx.check(mainTex->getFilter(osg::Texture::MIN_FILTER) == osg::Texture::NEAREST &&
                  mainTex->getFilter(osg::Texture::MAG_FILTER) == osg::Texture::NEAREST,
                  prefix + ": TextureImporter filterMode=Point is applied");
    }

    osg::Texture* ormTex = textureOf(geom, 3);
    ctx.check(ormTex != NULL && ormTex->getNumImages() > 0,
              prefix + ": slot 3 has the packed ORM texture");
    if (ormTex && ormTex->getNumImages() > 0)
    {
        osg::Vec4 c = ormTex->getImage(0)->getColor(0, 0);
        ctx.check(nearColor(c, osg::Vec4(1.0f, 0.25f, 0.25f, 1.0f)),
                  prefix + ": ORM fallback encodes AO/roughness/metallic scalars");
    }
    ctx.check(textureOf(geom, 2) != NULL, prefix + ": slot 2 has a default specular texture");
    ctx.check(textureOf(geom, 5) != NULL, prefix + ": slot 5 has a default emission texture");
}

static void checkSceneNode(Test::Context& ctx, osg::Node* scene, const std::string& prefix)
{
    ctx.check(scene != NULL, prefix + ": scene node is valid");
    if (!scene) return;
    ctx.check(scene->getName() == "Main", prefix + ": scene root is named after the scene file");
    std::string assetGuid;
    ctx.check(scene->getUserValue("unity_asset_guid", assetGuid) && assetGuid == kSceneGuid,
              prefix + ": scene exposes unity_asset_guid");

    osg::Node* rootNode = findNodeByName(scene, "Root");
    osg::MatrixTransform* root = dynamic_cast<osg::MatrixTransform*>(rootNode);
    ctx.check(root != NULL, prefix + ": Root transform node exists");
    if (root)
    {
        ctx.check(nearVec3(root->getMatrix().getTrans(), osg::Vec3d(-1.0, -3.0, 2.0)),
                  prefix + ": Root position is converted from Unity to OSG axes");
        float fov = 0.0f, nearClip = 0.0f, farClip = 0.0f;
        ctx.check(root->getUserValue("unity_camera_fov", fov) && nearValue(fov, 45.0f) &&
                  root->getUserValue("unity_camera_near", nearClip) && nearValue(nearClip, 0.1f) &&
                  root->getUserValue("unity_camera_far", farClip) && nearValue(farClip, 500.0f),
                  prefix + ": camera component metadata is attached to the transform");
    }

    osg::Node* cubeNode = findNodeByName(scene, "CubeA");
    osg::MatrixTransform* cube = dynamic_cast<osg::MatrixTransform*>(cubeNode);
    ctx.check(cube != NULL, prefix + ": CubeA transform node exists");
    if (cube)
    {
        ctx.check(cube->getParents().size() > 0 &&
                  dynamic_cast<osg::MatrixTransform*>(cube->getParent(0)) == root,
                  prefix + ": CubeA is parented under Root");
        ctx.check(nearVec3(cube->getMatrix().getTrans(), osg::Vec3d(0.0, 0.0, 1.0)),
                  prefix + ": CubeA local position is converted to OSG axes");
        osg::Vec3d xAxis = osg::Vec3d(1.0, 0.0, 0.0) * cube->getMatrix() -
                           cube->getMatrix().getTrans();
        ctx.check(nearValue((float)xAxis.length(), 2.0f),
                  prefix + ": CubeA local scale 2 is preserved");
        osg::Geometry* geom = firstGeometry(cube);
        osg::Vec3Array* verts = geom ? dynamic_cast<osg::Vec3Array*>(geom->getVertexArray()) : NULL;
        ctx.check(verts != NULL && verts->size() == 24,
                  prefix + ": builtin Unity cube primitive creates 24 vertices");
        checkMaterialAndTexture(ctx, geom, prefix);
    }

    osg::Node* prefabNode = findNodeByName(scene, "RenamedBox");
    osg::MatrixTransform* prefab = dynamic_cast<osg::MatrixTransform*>(prefabNode);
    ctx.check(prefab != NULL, prefix + ": prefab instance rename modification is applied");
    if (prefab)
    {
        ctx.check(nearVec3(prefab->getMatrix().getTrans(), osg::Vec3d(-10.0, 0.0, 4.0)),
                  prefix + ": prefab instance position modifications are applied");
        osg::Geometry* geom = firstGeometry(prefab);
        osg::Vec3Array* verts = geom ? dynamic_cast<osg::Vec3Array*>(geom->getVertexArray()) : NULL;
        ctx.check(verts != NULL && verts->size() > 100,
                  prefix + ": prefab builtin sphere primitive is created");
        osg::Material* mtl = materialOf(geom);
        ctx.check(mtl && nearColor(mtl->getDiffuse(osg::Material::FRONT_AND_BACK),
                                   osg::Vec4(0.5f, 0.25f, 0.125f, 1.0f)),
                  prefix + ": prefab m_Materials override references the scene material");
    }

    osg::Node* sunNode = findNodeByName(scene, "Sun");
    ctx.check(sunNode != NULL, prefix + ": light transform node exists");
    osg::Node* lightGeodeNode = findNodeByName(sunNode, "_Light");
    osg::Geode* lightGeode = lightGeodeNode ? lightGeodeNode->asGeode() : NULL;
    osg::Drawable* lightDrawable = (lightGeode && lightGeode->getNumDrawables() > 0) ?
        lightGeode->getDrawable(0) : NULL;
    LightDrawable* light = dynamic_cast<LightDrawable*>(lightDrawable);
    ctx.check(light != NULL, prefix + ": Light component creates a LightDrawable");
    if (light)
    {
        ctx.check(light->getDirectional(), prefix + ": Unity directional light stays directional");
        ctx.check(nearColor(osg::Vec4(light->getColor()[0], light->getColor()[1],
                                      light->getColor()[2], 1.0f),
                            osg::Vec4(0.5f, 0.45f, 0.4f, 1.0f)),
                  prefix + ": light color is scaled by intensity");
    }
}

static void testPackageLoad(Test::Context& ctx, const std::string& packageFile)
{
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFile(packageFile);
    checkSceneNode(ctx, scene.get(), "package");

    osg::ref_ptr<osgDB::Options> prefabOpt = new osgDB::Options("UnityAsset=Assets/Prefabs/Box.prefab");
    osg::ref_ptr<osg::Node> prefab = osgDB::readNodeFile(packageFile, prefabOpt.get());
    ctx.check(prefab.valid() && prefab->getName() == "Box",
              "package option: UnityAsset loads the requested prefab entry");
    if (prefab.valid())
    {
        std::string assetGuid;
        ctx.check(prefab->getUserValue("unity_asset_guid", assetGuid) && assetGuid == kPrefabGuid,
                  "package option: loaded prefab exposes its asset GUID");
        osg::Geometry* geom = firstGeometry(prefab.get());
        ctx.check(geom != NULL, "package option: prefab contains geometry");
    }

    osg::ref_ptr<osgDB::Options> sceneOpt = new osgDB::Options("UnityScene=Scenes/Main.unity");
    osg::ref_ptr<osg::Node> bySuffix = osgDB::readNodeFile(packageFile, sceneOpt.get());
    ctx.check(bySuffix.valid() && findNodeByName(bySuffix.get(), "CubeA") != NULL,
              "package option: UnityScene resolves a path suffix");

    osg::ref_ptr<osgDB::Options> missingOpt = new osgDB::Options("UnityAsset=Assets/Scenes/NoSuch.unity");
    osg::ref_ptr<osg::Node> missing = osgDB::readNodeFile(packageFile, missingOpt.get());
    ctx.check(!missing.valid(), "package option: unknown asset option fails without crashing");
}

static void testProjectLoad(Test::Context& ctx, const std::string& projectRoot)
{
    const std::string sceneFile = projectRoot + "/Assets/Scenes/Main.unity";
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFile(sceneFile);
    checkSceneNode(ctx, scene.get(), "project");

    osg::ref_ptr<osgDB::Options> rootOpt =
        new osgDB::Options(("UnityRoot=" + projectRoot).c_str());
    osg::ref_ptr<osg::Node> withRoot = osgDB::readNodeFile(sceneFile, rootOpt.get());
    ctx.check(withRoot.valid() && findNodeByName(withRoot.get(), "CubeA") != NULL,
              "project option: UnityRoot loads the scene from the given project root");

    osg::ref_ptr<osgDB::Options> assetOpt =
        new osgDB::Options("UnityAsset=Prefabs/Box.prefab");
    osg::ref_ptr<osg::Node> prefab = osgDB::readNodeFile(sceneFile, assetOpt.get());
    ctx.check(prefab.valid() && prefab->getName() == "Box",
              "project option: UnityAsset selects a prefab by path suffix");
    if (prefab.valid())
    {
        std::string assetGuid;
        ctx.check(prefab->getUserValue("unity_asset_guid", assetGuid) && assetGuid == kPrefabGuid,
                  "project option: selected prefab keeps its GUID");
    }

    osg::ref_ptr<osg::Node> pseudo = osgDB::readNodeFile(sceneFile + ".verse_unity");
    ctx.check(pseudo.valid() && findNodeByName(pseudo.get(), "RenamedBox") != NULL,
              "project: verse_unity pseudo extension loads the scene file");
}

int main(int argc, char** argv)
{
    // NoParameters: FixedFunctionRemoval in the default flags strips osg::Material on GL3/GLES
    // builds, while this plugin test checks that the loader creates the materials
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters(osgVerse::NoParameters));
    osgVerse::Test::Context ctx("unity_plugin");
    ctx.parse(arguments);
    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    // Create a small PNG texture fixture through the image writer plugin
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
        {
            osg::Vec4 color(x == 0 ? 1.0f : 0.0f, y == 0 ? 1.0f : 0.0f,
                            (x + y) % 2 ? 1.0f : 0.0f, 1.0f);
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
            image->setColor(color, x, y);
#else
            unsigned char* ptr = image->data(x, y);
            for (int c = 0; c < 4; ++c)
                ptr[c] = (unsigned char)(color[c] * 255.0f);
#endif
        }
    const std::string texFile = ctx.output("unity_tex_fixture.png");
    bool texWritten = osgDB::writeImageFile(*image, texFile);
    ctx.check(texWritten, "fixture: 2x2 PNG texture is written");
    std::string texBytes = loadFileBytes(texFile);
    ctx.check(!texBytes.empty(), "fixture: PNG fixture bytes are readable");
    if (!texWritten || texBytes.empty()) return ctx.finish();

    const std::string projectRoot = ctx.outputDir() + "/unity_project";
    std::vector<std::string> fixtureErrors;
    bool projectWritten = writeProjectFixture(projectRoot, texBytes, fixtureErrors);
    for (size_t i = 0; i < fixtureErrors.size(); ++i) ctx.note("fixture error: " + fixtureErrors[i]);
    ctx.check(projectWritten, "fixture: Unity project tree is created");

    const std::string packageFile = ctx.output("unity_fixture.unitypackage");
    bool packageWritten = writePackageFixture(packageFile, texBytes);
    ctx.check(packageWritten, "fixture: gzip tar unitypackage is created");

    if (packageWritten) testPackageLoad(ctx, packageFile);
    if (projectWritten) testProjectLoad(ctx, projectRoot);

    std::cout << (ctx.failures() == 0 ? "All Unity plugin checks passed.\n"
                                      : "Some Unity plugin checks failed.\n");
    return ctx.finish();
}
