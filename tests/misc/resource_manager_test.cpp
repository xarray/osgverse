/* resource_manager_test.cpp -- headless regression test for osgVerse::ResourceManager:
   observer ownership/expiry, resource hashes, scene graph sharing, and the GlobalNodeOptimizer
   automatic (SharingTextures) / explicit sharing hooks. No GL context is needed. */
#include <osg/Array>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/PrimitiveSet>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/observer_ptr>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include <pipeline/ResourceManager.h>
#include <pipeline/Global.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>

using namespace osgVerse;

static osg::ref_ptr<osg::Image> makeImage(int w, int h, unsigned char seed, const std::string& fileName)
{
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    unsigned char* data = image->data();
    for (int i = 0; i < w * h * 4; ++i) data[i] = (unsigned char)((i * 7 + seed * 13) & 0xff);
    if (!fileName.empty()) image->setFileName(fileName);
    return image;
}

static osg::ref_ptr<osg::Texture2D> makeTexture(osg::Image* image,
                                                osg::Texture::WrapMode wrap = osg::Texture::CLAMP)
{
    osg::ref_ptr<osg::Texture2D> texture = new osg::Texture2D(image);
    texture->setWrap(osg::Texture::WRAP_S, wrap);
    texture->setWrap(osg::Texture::WRAP_T, wrap);
    texture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    texture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    return texture;
}

static osg::ref_ptr<osg::Geometry> makeGeometry()
{
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array(3);
    (*vertices)[0].set(0.0f, 0.0f, 0.0f); (*vertices)[1].set(1.0f, 0.0f, 0.0f);
    (*vertices)[2].set(0.0f, 1.0f, 0.0f);
    osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(3);
    normals->assign(3, osg::Vec3(0.0f, 0.0f, 1.0f));
    osg::ref_ptr<osg::Vec2Array> texCoords = new osg::Vec2Array(3);
    (*texCoords)[0].set(0.0f, 0.0f); (*texCoords)[1].set(1.0f, 0.0f);
    (*texCoords)[2].set(0.0f, 1.0f);
    geom->setVertexArray(vertices.get());
    geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, texCoords.get());
    osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
    indices->push_back(0); indices->push_back(1); indices->push_back(2);
    geom->addPrimitiveSet(indices.get());
    return geom;
}

struct DuplicateScene
{
    osg::ref_ptr<osg::Group> root;
    osg::ref_ptr<osg::Geode> geodes[2];
    osg::ref_ptr<osg::Geometry> geometries[2];
    osg::ref_ptr<osg::Program> programs[2];
    osg::ref_ptr<osg::Texture2D> textures[2];
    osg::ref_ptr<osg::Image> images[2];
};

static DuplicateScene makeDuplicateScene(const std::string& textureFileName, unsigned char seed0,
                                         unsigned char seed1, const std::string& shaderSource)
{
    DuplicateScene scene;
    scene.root = new osg::Group; scene.root->setName("rm_test_root");
    for (int i = 0; i < 2; ++i)
    {
        scene.images[i] = makeImage(4, 4, i == 0 ? seed0 : seed1, textureFileName);
        scene.textures[i] = makeTexture(scene.images[i].get());
        scene.geometries[i] = makeGeometry();
        scene.geodes[i] = new osg::Geode;
        scene.geodes[i]->addDrawable(scene.geometries[i].get());
        scene.programs[i] = new osg::Program;
        scene.programs[i]->addShader(new osg::Shader(osg::Shader::VERTEX, shaderSource));
        scene.programs[i]->addShader(new osg::Shader(osg::Shader::FRAGMENT, shaderSource));
        osg::StateSet* ss = scene.geodes[i]->getOrCreateStateSet();
        ss->setTextureAttributeAndModes(0, scene.textures[i].get(), osg::StateAttribute::ON);
        ss->setAttributeAndModes(scene.programs[i].get(), osg::StateAttribute::ON);
        scene.root->addChild(scene.geodes[i].get());
    }
    return scene;
}

struct GeodeCollector : public osg::NodeVisitor
{
    GeodeCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}
    virtual void apply(osg::Geode& geode)
    { geodes.push_back(&geode); traverse(geode); }
    std::vector<osg::Geode*> geodes;
};

static osg::Texture* stateSetTexture(osg::Geode* geode)
{
    osg::StateSet* ss = geode ? geode->getStateSet() : NULL;
    return ss ? dynamic_cast<osg::Texture*>(
        ss->getTextureAttribute(0, osg::StateAttribute::TEXTURE)) : NULL;
}

static void testObservationAndPruning(osgVerse::Test::Context& ctx)
{
    ResourceManager* rm = ResourceManager::instance();
    rm->pruneExpired();

    // A second image with identical pixels but another file name shares the first one
    osg::ref_ptr<osg::Image> imgA = makeImage(4, 4, 7, "rm_content_a");
    osg::ref_ptr<osg::Image> imgB = makeImage(4, 4, 7, "rm_content_b");
    osg::Image* first = rm->shareImage(imgA.get(), true);
    ctx.check(first == imgA.get(), "shareImage() returns the input on first insertion");
    ctx.check(rm->shareImage(imgB.get(), true) == first, "equal image content shares one object");
    ctx.check(rm->getImage("rm_content_b") == first, "alias name resolves to the shared image");

    // The manager observes, it does not own: releasing the only reference expires the entry
    osg::observer_ptr<osg::Image> observed;
    size_t baseline = 0;
    {
        osg::ref_ptr<osg::Image> temp = makeImage(2, 2, 3, "rm_expire_image");
        observed = temp;
        baseline = rm->getImages().size();
        rm->shareImage(temp.get(), true);
        ctx.check(rm->getImages().size() == baseline + 1, "manager tracks the new image");
    }
    ctx.check(!observed.valid(), "manager does not keep released images alive");
    rm->pruneExpired();
    ctx.check(rm->getImages().size() == baseline, "pruneExpired() drops the released image entry");
    ctx.check(rm->getNameMap().find(ResourceManager::TypeAndName(ResourceManager::IMAGE, "rm_expire_image"))
              == rm->getNameMap().end(), "name map entry is removed with the expired image");

    // Buffer observer expiry
    size_t bufferBaseline = rm->getBuffers().size();
    {
        osg::ref_ptr<osg::Vec3Array> temp = new osg::Vec3Array(2);
        (*temp)[0].set(1.0f, 2.0f, 3.0f); (*temp)[1].set(4.0f, 5.0f, 6.0f);
        rm->shareBuffer(temp.get(), true);
        ctx.check(rm->getBuffers().size() == bufferBaseline + 1, "manager tracks the new buffer");
    }
    rm->pruneExpired();
    ctx.check(rm->getBuffers().size() == bufferBaseline, "pruneExpired() drops the released buffer entry");

    // Shader observer expiry
    size_t shaderBaseline = rm->getShaders().size();
    {
        osg::ref_ptr<osg::Shader> temp = new osg::Shader(osg::Shader::VERTEX, "void main() {}");
        temp->setName("rm_expire_shader");
        rm->shareShader(temp.get(), true);
        ctx.check(rm->getShaders().size() == shaderBaseline + 1, "manager tracks the new shader");
    }
    rm->pruneExpired();
    ctx.check(rm->getShaders().size() == shaderBaseline, "pruneExpired() drops the released shader entry");

    // Texture observer expiry (texture and image entries are independent)
    size_t textureBaseline = rm->getTextures().size();
    {
        osg::ref_ptr<osg::Image> tempImage = makeImage(2, 2, 5, "rm_expire_texture.png");
        osg::ref_ptr<osg::Texture2D> tempTexture = makeTexture(tempImage.get());
        rm->shareTexture(tempTexture.get(), true);
        ctx.check(rm->getTextures().size() == textureBaseline + 1, "manager tracks the new texture");
    }
    rm->pruneExpired();
    ctx.check(rm->getTextures().size() == textureBaseline, "pruneExpired() drops the released texture entry");
}

static void testHashSemantics(osgVerse::Test::Context& ctx)
{
    ResourceManager* rm = ResourceManager::instance();
    rm->pruneExpired();

    // Image layout is part of the hash and is verified by the file-name fast path
    osg::ref_ptr<osg::Image> layoutA = makeImage(2, 2, 9, "rm_layout_image");
    osg::ref_ptr<osg::Image> layoutB = makeImage(1, 4, 9, "rm_layout_image");
    rm->shareImage(layoutA.get(), true);
    osg::Image* sharedLayoutB = rm->shareImage(layoutB.get(), true);
    ctx.check(sharedLayoutB == layoutB.get() && sharedLayoutB != layoutA.get(),
              "images with the same file name but different layout are not merged");
    ctx.check(rm->getImages("rm_layout_image").size() == 2,
              "different layouts are both registered under the same name");

    // Buffer identity includes type/binding/mode metadata and bytes
    osg::ref_ptr<osg::Vec3Array> bufA = new osg::Vec3Array(4);
    for (int i = 0; i < 4; ++i) (*bufA)[i].set((float)i, (float)i + 1.0f, (float)i + 2.0f);
    bufA->setBinding(osg::Array::BIND_PER_VERTEX);
    osg::ref_ptr<osg::Vec3Array> bufB = new osg::Vec3Array(4);
    for (int i = 0; i < 4; ++i) (*bufB)[i].set((float)i, (float)i + 1.0f, (float)i + 2.0f);
    bufB->setBinding(osg::Array::BIND_PER_VERTEX);
    osg::BufferData* firstBuf = rm->shareBuffer(bufA.get(), true);
    ctx.check(firstBuf == bufA.get(), "shareBuffer() returns the input on first insertion");
    ctx.check(rm->shareBuffer(bufB.get(), true) == firstBuf, "equal arrays share one buffer");

    osg::ref_ptr<osg::Vec3Array> bufBinding = new osg::Vec3Array(4);
    for (int i = 0; i < 4; ++i) (*bufBinding)[i].set((float)i, (float)i + 1.0f, (float)i + 2.0f);
    bufBinding->setBinding(osg::Array::BIND_OVERALL);
    ctx.check(rm->shareBuffer(bufBinding.get(), true) != firstBuf,
              "arrays with different bindings are not merged");

    osg::ref_ptr<osg::FloatArray> sameBytesDifferentType = new osg::FloatArray(12);
    std::memcpy(&(*sameBytesDifferentType)[0], &(*bufA)[0], 12 * sizeof(float));
    sameBytesDifferentType->setBinding(osg::Array::BIND_PER_VERTEX);
    ctx.check(sameBytesDifferentType->getTotalDataSize() == bufA->getTotalDataSize(),
              "test setup: same byte size for type check");
    ctx.check(rm->shareBuffer(sameBytesDifferentType.get(), true) != firstBuf,
              "buffers with the same bytes but different array types are not merged");

    osg::ref_ptr<osg::DrawElementsUInt> primA = new osg::DrawElementsUInt(GL_TRIANGLES);
    primA->push_back(0); primA->push_back(1); primA->push_back(2);
    osg::ref_ptr<osg::DrawElementsUInt> primB = new osg::DrawElementsUInt(GL_TRIANGLES);
    primB->push_back(0); primB->push_back(1); primB->push_back(2);
    osg::BufferData* firstPrim = rm->shareBuffer(primA.get(), true);
    ctx.check(firstPrim == primA.get(), "shareBuffer() accepts primitive sets");
    ctx.check(rm->shareBuffer(primB.get(), true) == firstPrim, "equal index buffers share one object");
    osg::ref_ptr<osg::DrawElementsUInt> primStrip = new osg::DrawElementsUInt(GL_TRIANGLE_STRIP);
    primStrip->push_back(0); primStrip->push_back(1); primStrip->push_back(2);
    ctx.check(rm->shareBuffer(primStrip.get(), true) != firstPrim,
              "primitive sets with different modes are not merged");

    // Shader identity includes the shader type
    const std::string source = "void main() { gl_Position = vec4(0.0); }";
    osg::ref_ptr<osg::Shader> vsA = new osg::Shader(osg::Shader::VERTEX, source);
    vsA->setName("rm_shader_vs");
    osg::ref_ptr<osg::Shader> vsB = new osg::Shader(osg::Shader::VERTEX, source);
    osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT, source);
    fs->setName("rm_shader_fs");
    osg::Shader* firstShader = rm->shareShader(vsA.get(), true);
    ctx.check(firstShader == vsA.get(), "shareShader() returns the input on first insertion");
    ctx.check(rm->shareShader(vsB.get(), true) == firstShader, "equal shaders share one object");
    ctx.check(rm->shareShader(fs.get(), true) != firstShader,
              "vertex and fragment shaders with the same source are not merged");
    ctx.check(rm->getShader("rm_shader_vs") == firstShader, "shader name lookup returns the shared shader");

    // Texture identity includes parameters and images; file name fast path verifies layout
    osg::ref_ptr<osg::Image> texImgA = makeImage(4, 4, 21, "rm_tex_identity.png");
    osg::ref_ptr<osg::Image> texImgB = makeImage(4, 4, 21, "rm_tex_other_name.png");
    osg::ref_ptr<osg::Texture2D> texA = makeTexture(texImgA.get());
    osg::ref_ptr<osg::Texture2D> texB = makeTexture(texImgB.get());
    osg::Texture* firstTex = rm->shareTexture(texA.get(), true);
    ctx.check(firstTex == texA.get(), "shareTexture() returns the input on first insertion");
    ctx.check(rm->shareTexture(texB.get(), true) == firstTex,
              "equal textures with different image names share one texture object");

    osg::ref_ptr<osg::Image> wrapImg = makeImage(4, 4, 22, "rm_tex_wrap.png");
    osg::ref_ptr<osg::Texture2D> wrapA = makeTexture(wrapImg.get(), osg::Texture::CLAMP);
    osg::ref_ptr<osg::Texture2D> wrapB = makeTexture(wrapImg.get(), osg::Texture::REPEAT);
    ctx.check(Hash::getTexture(*wrapA, true) != Hash::getTexture(*wrapB, true),
              "texture hash includes wrap parameters");
    ctx.check(rm->shareTexture(wrapA.get(), true) == wrapA.get(),
              "first wrapping variant is inserted");
    ctx.check(rm->shareTexture(wrapB.get(), true) == wrapB.get(),
              "textures with different wrap modes are not merged");

    // File-name fast path: same name + same layout reuses the first texture even if pixels differ
    osg::ref_ptr<osg::Image> fastImgA = makeImage(4, 4, 31, "rm_tex_fast.png");
    osg::ref_ptr<osg::Image> fastImgB = makeImage(4, 4, 32, "rm_tex_fast.png");
    osg::ref_ptr<osg::Texture2D> fastA = makeTexture(fastImgA.get());
    osg::ref_ptr<osg::Texture2D> fastB = makeTexture(fastImgB.get());
    osg::Texture* firstFast = rm->shareTexture(fastA.get(), true);
    ctx.check(firstFast == fastA.get(), "fast-path first texture is inserted");
    ctx.check(rm->shareTexture(fastB.get(), true) == firstFast,
              "same texture file name and layout shares without hashing pixels");

    // Image file-name fast path behaves the same way
    osg::ref_ptr<osg::Image> imgFastA = makeImage(4, 4, 41, "rm_img_fast.png");
    osg::ref_ptr<osg::Image> imgFastB = makeImage(4, 4, 42, "rm_img_fast.png");
    ctx.check(rm->shareImage(imgFastA.get(), true) == imgFastA.get(),
              "fast-path first image is inserted");
    ctx.check(rm->shareImage(imgFastB.get(), true) == imgFastA.get(),
              "same image file name and layout shares without hashing pixels");

    // A texture name alone is not a source file name: procedurally generated textures (such
    // as glTF combined ORM maps) may share a name while their images have no file name and
    // different pixels, so they must fall back to the content hash instead of being merged
    osg::ref_ptr<osg::Image> namedImgA = makeImage(4, 4, 61, "");
    osg::ref_ptr<osg::Image> namedImgB = makeImage(4, 4, 62, "");
    osg::ref_ptr<osg::Texture2D> namedA = makeTexture(namedImgA.get());
    osg::ref_ptr<osg::Texture2D> namedB = makeTexture(namedImgB.get());
    namedA->setName("OcclusionRoughnessMetallic_");
    namedB->setName("OcclusionRoughnessMetallic_");
    ctx.check(rm->shareTexture(namedA.get(), true) == namedA.get(),
              "texture without a source image file name is inserted");
    ctx.check(rm->shareTexture(namedB.get(), true) != namedA.get(),
              "textures sharing only a name (no source file name) are not merged when pixels differ");
}

static void testShareNodeResources(osgVerse::Test::Context& ctx)
{
    ResourceManager* rm = ResourceManager::instance();
    DuplicateScene scene = makeDuplicateScene("rm_node_tex.png", 51, 52,
        "void main() { gl_Position = vec4(0.1, 0.2, 0.3, 1.0); }");
    scene.geodes[1]->getStateSet()->setTextureAttributeAndModes(0, scene.textures[1].get(),
        osg::StateAttribute::ON | osg::StateAttribute::PROTECTED);

    ctx.check(scene.textures[0].get() != scene.textures[1].get(), "scene starts with distinct textures");
    ctx.check(scene.geometries[0]->getVertexArray() != scene.geometries[1]->getVertexArray(),
              "scene starts with distinct vertex arrays");
    ctx.check(scene.programs[0]->getShader(0) != scene.programs[1]->getShader(0),
              "scene starts with distinct shader objects");

    // Default: without a sharing mask nothing is shared
    rm->shareNodeResources(*scene.root, ResourceManager::SHARE_ALL);
    osg::Texture* skipped0 = dynamic_cast<osg::Texture*>(
        scene.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
    osg::Texture* skipped1 = dynamic_cast<osg::Texture*>(
        scene.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
    ctx.check(skipped0 != NULL && skipped1 != NULL && skipped0 != skipped1,
              "shareNodeResources() skips nodes without sharing mask");
    ctx.check(scene.geometries[0]->getVertexArray() != scene.geometries[1]->getVertexArray(),
              "skipped nodes keep distinct buffers");
    ctx.check(scene.programs[0]->getShader(0) != scene.programs[1]->getShader(0),
              "skipped nodes keep distinct shaders");

    ResourceManager::setSharingMask(*scene.root, ResourceManager::SHARE_ALL);
    rm->shareNodeResources(*scene.root, ResourceManager::SHARE_ALL);

    osg::StateSet* ss0 = scene.geodes[0]->getStateSet();
    osg::StateSet* ss1 = scene.geodes[1]->getStateSet();
    osg::Texture* sharedTex = dynamic_cast<osg::Texture*>(
        ss0->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
    ctx.check(sharedTex != NULL && sharedTex == ss1->getTextureAttribute(0, osg::StateAttribute::TEXTURE),
              "shareNodeResources() shares texture objects in StateSets");
    osg::Image* sharedImg = sharedTex ? sharedTex->getImage(0) : NULL;
    ctx.check(sharedImg != NULL && sharedImg == scene.textures[1]->getImage(0),
              "shareNodeResources() shares images referenced by textures");

    const osg::StateSet::RefAttributePair* pair1 =
        ss1->getTextureAttributePair(0, osg::StateAttribute::TEXTURE);
    ctx.check(pair1 != NULL && pair1->second == osg::StateAttribute::PROTECTED,
              "texture attribute override/protected value is preserved when replacing the texture");
#ifdef OSG_GL_FIXED_FUNCTION_AVAILABLE
    ctx.check((ss1->getTextureMode(0, GL_TEXTURE_2D) & osg::StateAttribute::PROTECTED) != 0 &&
              (ss1->getTextureMode(0, GL_TEXTURE_2D) & osg::StateAttribute::ON) != 0,
              "associated texture GL mode stays enabled and keeps the protected flag");
#else
    ctx.note("associated texture GL mode check skipped: OSG built without fixed-function texture modes");
#endif

    osg::Geometry* g0 = scene.geometries[0].get();
    osg::Geometry* g1 = scene.geometries[1].get();
    ctx.check(g0->getVertexArray() != NULL && g0->getVertexArray() == g1->getVertexArray(),
              "shareNodeResources() shares vertex arrays");
    ctx.check(g0->getNormalArray() != NULL && g0->getNormalArray() == g1->getNormalArray(),
              "shareNodeResources() shares normal arrays");
    ctx.check(g0->getTexCoordArray(0) != NULL && g0->getTexCoordArray(0) == g1->getTexCoordArray(0),
              "shareNodeResources() shares texture coordinate arrays");
    ctx.check(g0->getNumPrimitiveSets() == 1 && g1->getNumPrimitiveSets() == 1 &&
              g0->getPrimitiveSet(0) == g1->getPrimitiveSet(0),
              "shareNodeResources() shares primitive/index buffers");
    ctx.check(scene.programs[0]->getNumShaders() == 2 && scene.programs[1]->getNumShaders() == 2,
              "programs keep both shader stages after sharing");
    ctx.check(scene.programs[0]->getShader(0) == scene.programs[1]->getShader(0) &&
              scene.programs[0]->getShader(1) == scene.programs[1]->getShader(1),
              "shareNodeResources() shares shaders inside programs");
}

static void testGlobalNodeOptimizer(osgVerse::Test::Context& ctx)
{
    InitParameters params = defaultInitParameters(DefaultParameters);
    ctx.check((DefaultParameters & SharingTextures) != 0,
              "DefaultParameters enables SharingTextures");
    ctx.check(params.nodeOptimizer.get() != NULL, "defaultInitParameters() creates a node optimizer");

    // Automatic hook is gated by SharingTextures
    InitParameters noParams = defaultInitParameters(NoParameters);
    ctx.check(noParams.nodeOptimizer.get() != NULL, "NoParameters still creates a node optimizer");
    DuplicateScene gated = makeDuplicateScene("rm_gate_tex.png", 61, 62,
        "void main() { gl_Position = vec4(0.4, 0.5, 0.6, 1.0); }");
    noParams.nodeOptimizer.get()->shareTextures(*gated.root);
    ctx.check(gated.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) !=
              gated.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE),
              "shareTextures() does nothing when SharingTextures is disabled");
    ResourceManager::setSharingMask(*gated.root, ResourceManager::SHARE_ALL);
    params.nodeOptimizer.get()->shareTextures(*gated.root);
    ctx.check(gated.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) ==
              gated.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE),
              "shareTextures() shares textures when SharingTextures is enabled");

    // Explicit calls force buffer/shader sharing even without automatic flags
    DuplicateScene forced = makeDuplicateScene("rm_forced_tex.png", 71, 72,
        "void main() { gl_Position = vec4(0.7, 0.8, 0.9, 1.0); }");
    osg::Texture* tex0 = dynamic_cast<osg::Texture*>(
        forced.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
    osg::Texture* tex1 = dynamic_cast<osg::Texture*>(
        forced.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
    ctx.check(tex0 != tex1, "forced scene starts with distinct textures");
    ResourceManager::setSharingMask(*forced.root, ResourceManager::SHARE_ALL);
    noParams.nodeOptimizer.get()->shareBuffers(*forced.root);
    ctx.check(forced.geometries[0]->getVertexArray() == forced.geometries[1]->getVertexArray() &&
              forced.geometries[0]->getPrimitiveSet(0) == forced.geometries[1]->getPrimitiveSet(0),
              "explicit shareBuffers() forces buffer sharing");
    ctx.check(forced.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) == tex0 &&
              forced.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) == tex1,
              "explicit shareBuffers() leaves textures untouched");
    noParams.nodeOptimizer.get()->shareShaders(*forced.root);
    ctx.check(forced.programs[0]->getShader(0) == forced.programs[1]->getShader(0) &&
              forced.programs[0]->getShader(1) == forced.programs[1]->getShader(1),
              "explicit shareShaders() forces shader sharing");
    ctx.check(forced.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) == tex0 &&
              forced.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) == tex1,
              "explicit shareShaders() leaves textures untouched");
    noParams.nodeOptimizer.get()->shareResources(*forced.root, true, false, false);
    ctx.check(forced.geodes[0]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE) ==
              forced.geodes[1]->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE),
              "explicit shareResources(true, ...) forces texture sharing");

    // End-to-end: reading a scene with the default read callback shares textures automatically
    // when the scene root carries a sharing mask
    DuplicateScene readScene = makeDuplicateScene("rm_auto_read.png", 81, 82,
        "void main() { gl_Position = vec4(0.2, 0.6, 0.4, 1.0); }");
    ResourceManager::setSharingMask(*readScene.root, ResourceManager::SHARE_ALL);
    std::string file = ctx.output("resource_manager_auto.osgb");
    ctx.check(osgDB::writeNodeFile(*readScene.root, file), "auto-read test scene writes to .osgb");
    osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
    ctx.check(loaded.valid(), "auto-read test scene reads back");
    if (loaded.valid())
    {
        GeodeCollector collector; loaded->accept(collector);
        ctx.check(collector.geodes.size() == 2, "read scene contains two geodes");
        if (collector.geodes.size() == 2)
        {
            osg::StateSet* rss0 = collector.geodes[0]->getStateSet();
            osg::StateSet* rss1 = collector.geodes[1]->getStateSet();
            osg::Texture* rtex0 = rss0 ? dynamic_cast<osg::Texture*>(
                rss0->getTextureAttribute(0, osg::StateAttribute::TEXTURE)) : NULL;
            osg::Texture* rtex1 = rss1 ? dynamic_cast<osg::Texture*>(
                rss1->getTextureAttribute(0, osg::StateAttribute::TEXTURE)) : NULL;
            ctx.check(rtex0 != NULL && rtex0 == rtex1,
                      "GlobalNodeOptimizer automatically shares textures when reading a scene");
            ctx.check(rtex0 != NULL && rtex0->getImage(0) != NULL &&
                      rtex0->getImage(0) == (rtex1 ? rtex1->getImage(0) : NULL),
                      "automatically shared texture references one image");
        }
    }
    ctx.check(ResourceManager::instance()->getTexture("rm_auto_read.png") != NULL,
              "automatically read texture is registered in ResourceManager");
    loaded = NULL;
    ResourceManager::instance()->pruneExpired();
    ctx.check(ResourceManager::instance()->getTexture("rm_auto_read.png") == NULL,
              "released read scene texture is pruned from ResourceManager");

    // Without a sharing mask, automatic read sharing leaves the scene untouched
    DuplicateScene noMaskScene = makeDuplicateScene("rm_auto_nomask.png", 83, 84,
        "void main() { gl_Position = vec4(0.5, 0.2, 0.7, 1.0); }");
    std::string noMaskFile = ctx.output("resource_manager_auto_nomask.osgb");
    ctx.check(osgDB::writeNodeFile(*noMaskScene.root, noMaskFile), "unmasked scene writes to .osgb");
    osg::ref_ptr<osg::Node> noMaskLoaded = osgDB::readNodeFile(noMaskFile);
    ctx.check(noMaskLoaded.valid(), "unmasked scene reads back");
    if (noMaskLoaded.valid())
    {
        GeodeCollector collector; noMaskLoaded->accept(collector);
        ctx.check(collector.geodes.size() == 2, "unmasked scene contains two geodes");
        if (collector.geodes.size() == 2)
        {
            osg::Texture* t0 = stateSetTexture(collector.geodes[0]);
            osg::Texture* t1 = stateSetTexture(collector.geodes[1]);
            ctx.check(t0 != NULL && t1 != NULL && t0 != t1,
                      "GlobalNodeOptimizer skips scenes without sharing mask");
        }
    }
    ctx.check(ResourceManager::instance()->getTexture("rm_auto_nomask.png") == NULL,
              "unmasked read scene texture is not registered in ResourceManager");
}

static void testSharingMaskSemantics(osgVerse::Test::Context& ctx)
{
    ResourceManager* rm = ResourceManager::instance();
    const std::string shader = "void main() { gl_Position = vec4(0.3, 0.4, 0.5, 1.0); }";

    // Inherited ON from root applies to children
    DuplicateScene inherited = makeDuplicateScene("rm_mask_inherit.png", 101, 102, shader);
    ctx.check(ResourceManager::getSharingMask(*inherited.root) == ResourceManager::SHARE_NONE &&
              ResourceManager::getSharingMaskFlags(*inherited.root) == 0,
              "sharing mask and flags are unset by default");
    ResourceManager::setSharingMask(*inherited.root, ResourceManager::SHARE_IMAGES);
    ctx.check(ResourceManager::getSharingMask(*inherited.root) == ResourceManager::SHARE_IMAGES &&
              ResourceManager::getSharingMaskFlags(*inherited.root) == osg::StateAttribute::ON,
              "setSharingMask() stores mask and ON flag as user values");
    rm->shareNodeResources(*inherited.root, ResourceManager::SHARE_ALL);
    osg::Texture* i0 = stateSetTexture(inherited.geodes[0].get());
    osg::Texture* i1 = stateSetTexture(inherited.geodes[1].get());
    ctx.check(i0 != NULL && i1 != NULL && i0 != i1, "SHARE_IMAGES does not share textures");
    ctx.check(i0 && i1 && i0->getImage(0) != NULL && i0->getImage(0) == i1->getImage(0),
              "root sharing mask is inherited by children");
    ctx.check(inherited.geometries[0]->getVertexArray() != inherited.geometries[1]->getVertexArray(),
              "SHARE_IMAGES leaves buffers untouched");

    // OFF on a child disables sharing for it
    DuplicateScene offScene = makeDuplicateScene("rm_mask_off.png", 111, 112, shader);
    ResourceManager::setSharingMask(*offScene.root, ResourceManager::SHARE_IMAGES | ResourceManager::SHARE_TEXTURES);
    ResourceManager::setSharingMask(*offScene.geodes[1], ResourceManager::SHARE_NONE, osg::StateAttribute::OFF);
    rm->shareNodeResources(*offScene.root, ResourceManager::SHARE_ALL);
    osg::Texture* o0 = stateSetTexture(offScene.geodes[0].get());
    osg::Texture* o1 = stateSetTexture(offScene.geodes[1].get());
    ctx.check(o0 != NULL && o1 != NULL && o0 != o1, "OFF on a child disables inherited sharing");
    ctx.check(o0 && o1 && o0->getImage(0) != o1->getImage(0),
              "OFF on a child keeps its images unshared");

    // Parent OVERRIDE replaces child's own setting; PROTECTED resists it
    DuplicateScene overrideScene = makeDuplicateScene("rm_mask_override.png", 121, 122, shader);
    ResourceManager::setSharingMask(*overrideScene.root, ResourceManager::SHARE_IMAGES | ResourceManager::SHARE_TEXTURES,
                                    osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    ResourceManager::setSharingMask(*overrideScene.geodes[1], ResourceManager::SHARE_NONE, osg::StateAttribute::ON);
    rm->shareNodeResources(*overrideScene.root, ResourceManager::SHARE_ALL);
    osg::Texture* v0 = stateSetTexture(overrideScene.geodes[0].get());
    osg::Texture* v1 = stateSetTexture(overrideScene.geodes[1].get());
    ctx.check(v0 != NULL && v0 == v1, "parent OVERRIDE forces child sharing mask");

    DuplicateScene protectedScene = makeDuplicateScene("rm_mask_protected.png", 131, 132, shader);
    ResourceManager::setSharingMask(*protectedScene.root, ResourceManager::SHARE_ALL,
                                    osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    ResourceManager::setSharingMask(*protectedScene.geodes[1], ResourceManager::SHARE_NONE,
                                    osg::StateAttribute::ON | osg::StateAttribute::PROTECTED);
    rm->shareNodeResources(*protectedScene.root, ResourceManager::SHARE_ALL);
    osg::Texture* p0 = stateSetTexture(protectedScene.geodes[0].get());
    osg::Texture* p1 = stateSetTexture(protectedScene.geodes[1].get());
    ctx.check(p0 != NULL && p1 != NULL && p0 != p1, "PROTECTED child resists parent OVERRIDE");
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::Test::Context ctx("resource_manager");
    ctx.parse(arguments);
    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    testObservationAndPruning(ctx);
    testHashSemantics(ctx);
    testShareNodeResources(ctx);
    testSharingMaskSemantics(ctx);
    testGlobalNodeOptimizer(ctx);

    std::cout << (ctx.failures() == 0 ? "All ResourceManager checks passed.\n"
                                      : "Some ResourceManager checks failed.\n");
    return ctx.finish();
}
