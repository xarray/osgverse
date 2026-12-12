#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Texture2D>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <iostream>
#include <string>
#include <vector>

#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif

// End-to-end test for the "pbrlayout" pseudo-loader (TODO P2.0: "伪插件自动替换 PBR 贴图顺序").
// Two real-world layouts are written to disk, read back through "<file>.<layout>.pbrlayout" and
// checked: the occlusion / roughness / metallic components must end up in the R / G / B channels
// of the texture bound to unit 3.
//
//   packed   : one texture holding O,R,M in R,G,B and the layout string "O1R1M1"
//   separate : three textures each holding one value in R and the layout string "O1,R1,M1"
//
// No GL context is needed: only osg::Image data is inspected.

static int g_failures = 0;
static void check(bool ok, const std::string& what)
{
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << "\n";
    if (!ok) ++g_failures;
}

static osg::Image* makeImage(unsigned char r, unsigned char g, unsigned char b)
{
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    unsigned char* data = image->data();
    for (int i = 0; i < 4; ++i)
    { data[i * 4] = r; data[i * 4 + 1] = g; data[i * 4 + 2] = b; data[i * 4 + 3] = 255; }
    return image.release();
}

struct Scenario
{
    const char* name;
    std::vector<osg::Vec3> unitColors;  // RGB content of each texture unit
    const char* layout;                 // layout string, one entry per texture unit
    osg::Vec3 expected;                 // expected ORM pixel
};

static void runScenario(const Scenario& s, const std::string& baseName)
{
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(osg::createTexturedQuadGeometry(osg::Vec3(), osg::X_AXIS, osg::Y_AXIS));
    osg::StateSet* ss = geode->getOrCreateStateSet();
    for (size_t i = 0; i < s.unitColors.size(); ++i)
    {
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(makeImage((unsigned char)s.unitColors[i][0],
                                (unsigned char)s.unitColors[i][1],
                                (unsigned char)s.unitColors[i][2]));
        ss->setTextureAttributeAndModes((unsigned int)i, tex.get());
    }

    std::string fileName = baseName + "_" + s.name + ".osgb";
    if (!osgDB::writeNodeFile(*geode, fileName))
    {
        std::cout << "FAILED to write " << fileName << "\n"; ++g_failures; return;
    }

    // The layout string is part of the pseudo file name
    std::string pseudoName = fileName + "." + s.layout + ".pbrlayout";
    osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(pseudoName, new osgDB::Options);
    if (!loaded.valid())
    {
        std::cout << "FAILED to read " << pseudoName << "\n"; ++g_failures; return;
    }

    osg::Geode* readGeode = dynamic_cast<osg::Geode*>(loaded.get());
    if (!readGeode && loaded->asGroup() && loaded->asGroup()->getNumChildren() > 0)
        readGeode = loaded->asGroup()->getChild(0)->asGeode();
    check(readGeode != NULL, std::string(s.name) + ": result is a Geode");
    if (!readGeode) return;

    osg::StateSet* outSS = readGeode->getOrCreateStateSet();
    osg::Texture* ormTex = dynamic_cast<osg::Texture*>(
        outSS->getTextureAttribute(3, osg::StateAttribute::TEXTURE));
    osg::Image* orm = ormTex ? ormTex->getImage(0) : NULL;
    check(orm != NULL, std::string(s.name) + ": ORM texture is bound to unit 3");
    if (!orm) return;

    check(orm->getPixelFormat() == GL_RGB && orm->getDataType() == GL_UNSIGNED_BYTE,
          std::string(s.name) + ": ORM image is 8-bit RGB");
    check(orm->s() == 2 && orm->t() == 2, std::string(s.name) + ": ORM keeps the source resolution");

    const unsigned char* data = orm->data();
    if (!data) return;
    std::cout << "         first ORM pixel = (" << (int)data[0] << ", " << (int)data[1]
              << ", " << (int)data[2] << "), expected (" << (int)s.expected[0] << ", "
              << (int)s.expected[1] << ", " << (int)s.expected[2] << ")\n";
    check(data[0] == (unsigned char)s.expected[0], std::string(s.name) + ": occlusion in R");
    check(data[1] == (unsigned char)s.expected[1], std::string(s.name) + ": roughness in G");
    check(data[2] == (unsigned char)s.expected[2], std::string(s.name) + ": metallic in B");

    bool uniform = true;
    for (int i = 0; i < 4; ++i)
        if (data[i * 3] != (unsigned char)s.expected[0]
            || data[i * 3 + 1] != (unsigned char)s.expected[1]
            || data[i * 3 + 2] != (unsigned char)s.expected[2]) uniform = false;
    check(uniform, std::string(s.name) + ": every pixel was packed (stride bug would break this)");
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    std::string baseName = "pbr_layout_test";
    arguments.read("--file", baseName);

    Scenario scenarios[2] =
    {
        { "packed", { osg::Vec3(10, 20, 30) }, "O1R1M1", osg::Vec3(10, 20, 30) },
        { "separate", { osg::Vec3(10, 0, 0), osg::Vec3(20, 0, 0), osg::Vec3(30, 0, 0) },
          "O1,R1,M1", osg::Vec3(10, 20, 30) }
    };
    for (int i = 0; i < 2; ++i) runScenario(scenarios[i], baseName);

    // An odd parameter string must not read past the end of the string
    osg::ref_ptr<osg::Node> odd = osgDB::readNodeFile(
        baseName + "_packed.osgb.O1R.pbrlayout", new osgDB::Options);
    check(odd.valid(), "an odd-length layout string is handled without failing");

    std::cout << (g_failures == 0 ? "All PBR layout checks passed.\n"
                                  : std::to_string(g_failures) + " check(s) failed.\n");
    return (g_failures == 0) ? 0 : 1;
}
