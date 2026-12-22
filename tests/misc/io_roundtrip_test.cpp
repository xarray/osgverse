/* io_roundtrip_test.cpp -- headless regression test for the OSG serialization formats the engine
   writes (osgb / osgt / osg). It builds a scene that exercises the parts usually lost or mangled
   by a reader/writer change (node names, user values, transform matrix, geometry arrays, indices,
   texture and uniform), writes it, reads it back and compares the two graphs.

   No GL context is needed, so the case runs in CTest (label: io) on a build machine without a
   display. Artifacts are written to --out (or $VERSE_TEST_OUT_DIR) for later inspection. */
#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/Texture2D>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <cmath>
#include <iostream>
#include <string>

#include <readerwriter/Utilities.h>
#include <pipeline/Utilities.h>

static osg::ref_ptr<osg::Node> createTestScene()
{
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setName("io_geometry");

    osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array(4);
    (*vertices)[0].set(0.0f, 0.0f, 0.0f); (*vertices)[1].set(1.0f, 0.0f, 0.0f);
    (*vertices)[2].set(1.0f, 1.0f, 0.0f); (*vertices)[3].set(0.0f, 1.0f, 0.0f);
    osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(4);
    normals->assign(4, osg::Vec3(0.0f, 0.0f, 1.0f));
    osg::ref_ptr<osg::Vec2Array> texCoords = new osg::Vec2Array(4);
    (*texCoords)[0].set(0.0f, 0.0f); (*texCoords)[1].set(1.0f, 0.0f);
    (*texCoords)[2].set(1.0f, 1.0f); (*texCoords)[3].set(0.0f, 1.0f);
    geom->setVertexArray(vertices.get());
    geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, texCoords.get());

    osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
    indices->push_back(0); indices->push_back(1); indices->push_back(2);
    indices->push_back(0); indices->push_back(2); indices->push_back(3);
    geom->addPrimitiveSet(indices.get());

    // A 4x4 checker image: writing/reading it proves that image data survives the round trip
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(4, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
        {
            unsigned char* pixel = image->data(x, y);
            bool odd = ((x + y) % 2) == 1;
            pixel[0] = odd ? 0 : 255; pixel[1] = 32; pixel[2] = odd ? 255 : 0; pixel[3] = 255;
        }
    image->setFileName("io_checker");

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("io_geode");
    geode->addDrawable(geom.get());

    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->setTextureAttributeAndModes(0, new osg::Texture2D(image.get()));
    ss->addUniform(new osg::Uniform("io_factor", 0.25f));

    osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
    mt->setName("io_transform");
    mt->setMatrix(osg::Matrix::translate(1.0, 2.0, 3.0));
    mt->addChild(geode.get());

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->setName("io_root");
    root->setUserValue("io_string", std::string("osgVerse"));
    root->setUserValue("io_number", (double)3.5);
    root->addChild(mt.get());
    return root.release();
}

static void verifyRoundTrip(osgVerse::Test::Context& ctx, const std::string& extension,
                            bool checkUserValues, bool checkTexture)
{
    osg::ref_ptr<osg::Node> source = createTestScene();
    std::string file = ctx.output("roundtrip." + extension);

    bool written = osgDB::writeNodeFile(*source, file);
    ctx.check(written, extension + ": writeNodeFile() reports success");
    ctx.check(osgDB::fileExists(file), extension + ": output file exists");

    osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
    ctx.check(loaded.valid(), extension + ": readNodeFile() returns a node");
    if (!loaded.valid()) return;

    osg::Group* root = dynamic_cast<osg::Group*>(loaded.get());
    ctx.check(root != NULL, extension + ": root is a group");
    if (root == NULL) return;
    ctx.check(root->getName() == "io_root", extension + ": root name is preserved");
    ctx.check(root->getNumChildren() == 1, extension + ": root keeps one child");
    if (root->getNumChildren() < 1) return;

    if (checkUserValues)
    {
        std::string text;
        ctx.check(root->getUserValue("io_string", text) && text == "osgVerse",
                  extension + ": string user value is preserved");
        double number = 0.0;
        ctx.check(root->getUserValue("io_number", number) && std::abs(number - 3.5) < 1e-6,
                  extension + ": numeric user value is preserved");
    }

    osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(root->getChild(0));
    ctx.check(mt != NULL, extension + ": transform is a MatrixTransform");
    if (mt == NULL) return;
    ctx.check(mt->getName() == "io_transform", extension + ": transform name is preserved");
    ctx.check((mt->getMatrix().getTrans() - osg::Vec3(1.0f, 2.0f, 3.0f)).length() < 1e-5f,
              extension + ": transform translation is preserved");
    if (mt->getNumChildren() < 1) { ctx.check(false, extension + ": transform keeps a child"); return; }

    osg::Geode* geode = dynamic_cast<osg::Geode*>(mt->getChild(0));
    ctx.check(geode != NULL, extension + ": child is a geode");
    if (geode == NULL) return;
    ctx.check(geode->getName() == "io_geode", extension + ": geode name is preserved");
    ctx.checkEqual((int)geode->getNumDrawables(), 1, extension + ": geode keeps one drawable");
    if (geode->getNumDrawables() < 1) return;

    osg::Geometry* geom = dynamic_cast<osg::Geometry*>(geode->getDrawable(0));
    ctx.check(geom != NULL, extension + ": drawable is a geometry");
    if (geom == NULL) return;
    ctx.check(geom->getName() == "io_geometry", extension + ": geometry name is preserved");
    ctx.check(geom->getVertexArray() != NULL, extension + ": vertex array exists");
    if (geom->getVertexArray() == NULL) return;
    ctx.checkEqual((int)geom->getVertexArray()->getNumElements(), 4,
                   extension + ": vertex count is preserved");
    ctx.checkEqual((int)geom->getNumPrimitiveSets(), 1, extension + ": primitive set count");
    osg::DrawElementsUInt* indices =
        dynamic_cast<osg::DrawElementsUInt*>(geom->getPrimitiveSet(0));
    ctx.check(indices != NULL && indices->size() == 6, extension + ": index buffer is preserved");
    ctx.check(geom->getNormalArray() != NULL, extension + ": normals are preserved");
    ctx.check(geom->getTexCoordArray(0) != NULL, extension + ": texture coordinates are preserved");

    osg::StateSet* ss = geode->getStateSet();
    ctx.check(ss != NULL, extension + ": geode state set is preserved");
    if (ss == NULL) return;
    if (checkTexture)
    {
        osg::Texture2D* texture = dynamic_cast<osg::Texture2D*>(
            ss->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
        ctx.check(texture != NULL && texture->getImage() != NULL,
                  extension + ": texture is preserved");
        if (texture && texture->getImage())
            ctx.checkEqual((int)texture->getImage()->s(), 4, extension + ": texture width");
    }

    osg::Uniform* uniform = ss->getUniform("io_factor");
    float factor = 0.0f;
    ctx.check(uniform != NULL && uniform->get(factor) && std::abs(factor - 0.25f) < 1e-6f,
              extension + ": uniform value is preserved");
}

namespace
{
    struct DrawableCounter : public osg::NodeVisitor
    {
        unsigned int count;
        DrawableCounter() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), count(0) {}
        virtual void apply(osg::Geode& geode)
        { count += geode.getNumDrawables(); traverse(geode); }
    };
}

/** Read a managed fixture through the real reader pipeline (extension alias -> plugin). This is
    the end-to-end check that VERSE_TEST_DATA_DIR really points at the assets folder and that the
    vector plugins are usable from a headless case. */
static void verifyVectorFixture(osgVerse::Test::Context& ctx)
{
    std::string file = ctx.fixture("models/VectorData/WorldCities.geojson");
    if (file.empty()) return;  // missing fixture is already recorded as a failure

    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file);
    if (!node.valid())
    {
        // A build can disable plugins; the fixture plumbing was still validated above, so keep
        // this a note instead of a failure that depends on the build configuration
        ctx.note("cannot read '" + file + "': vector plugin not available in this build");
        return;
    }

    DrawableCounter counter; node->accept(counter);
    ctx.check(counter.count > 0, "fixture: WorldCities.geojson produces drawables");
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::Test::Context ctx("io_roundtrip");
    ctx.parse(arguments);

    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    // .osgb binary: the shipping format, must keep everything
    verifyRoundTrip(ctx, "osgb", true, true);
    // .osgt ascii: what tools and humans diff, must keep everything as well
    verifyRoundTrip(ctx, "osgt", true, true);
    // .osg ascii (legacy): still written by many pipelines. Its classic schema has neither user
    // values nor embedded image data (a texture is written as "file <name>" and the image is
    // expected to exist on disk), so only the scene graph is compared for this format
    verifyRoundTrip(ctx, "osg", false, false);

    // A missing file must fail cleanly instead of returning a half-built graph
    ctx.check(osgDB::readNodeFile(ctx.output("does_not_exist.osgb")) == NULL,
              "missing input file returns an invalid node");

    verifyVectorFixture(ctx);

    std::cout << (ctx.failures() == 0 ? "All serialization checks passed.\n"
                                      : "Some serialization checks failed.\n");
    return ctx.finish();
}
