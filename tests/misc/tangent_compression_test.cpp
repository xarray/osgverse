/* tangent_compression_test.cpp -- headless checks for optional, lossless tangent (attribute 6)
   support in the compression paths:
     * MeshOptimizer  : MOP1 + optional MOT1 trailer, default off, old-format compatible
     * DracoProcessor : optional GENERIC 4-component float attribute, default off
     * MeshOptGeometry / DracoGeometry wrappers (.osgb) via flag and option string
     * ReaderWriterGLTF (.glb/.gltf) via MeshOptTangents / IncludeTangents option string

   Every path is verified twice: default output must stay unchanged (no tangent data), and
   enabled output must round-trip the tangent attribute without loss. */
#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/PrimitiveSet>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/Options>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <readerwriter/DracoProcessor.h>
#include <wrappers/Export.h>

using namespace osgVerse;

static const char kMot1Bytes[4] = { 0x31, 0x54, 0x4F, 0x4D };  // little-endian 0x4D4F5431 ('MOT1')

static const osg::Vec3 kPositions[4] = {
    osg::Vec3(0.0f, 0.0f, 0.0f), osg::Vec3(1.0f, 0.0f, 0.0f),
    osg::Vec3(1.0f, 1.0f, 0.0f), osg::Vec3(0.0f, 1.0f, 0.0f)
};
static const osg::Vec4 kTangents[4] = {
    osg::Vec4(1.0f, 0.0f, 0.0f, 1.0f), osg::Vec4(0.0f, 1.0f, 0.0f, 1.0f),
    osg::Vec4(-1.0f, 0.0f, 0.0f, -1.0f), osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f)
};

static osg::Geometry* createGeometry(bool withTangents)
{
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(4);
    osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(4);
    osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array(4);
    for (unsigned int i = 0; i < 4; ++i)
    {
        (*va)[i] = kPositions[i];
        (*na)[i].set(0.0f, 0.0f, 1.0f);
        (*ta)[i].set(i >= 1 ? 1.0f : 0.0f, i >= 2 ? 1.0f : 0.0f);
    }
    geom->setVertexArray(va.get());
    geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, ta.get());
    if (withTangents)
    {
        osg::ref_ptr<osg::Vec4Array> ga = new osg::Vec4Array(4);
        for (unsigned int i = 0; i < 4; ++i) (*ga)[i] = kTangents[i];
        geom->setVertexAttribArray(6, ga.get());
        geom->setVertexAttribBinding(6, osg::Geometry::BIND_PER_VERTEX);
    }

    osg::ref_ptr<osg::DrawElementsUShort> de = new osg::DrawElementsUShort(GL_TRIANGLES, 6);
    (*de)[0] = 0; (*de)[1] = 1; (*de)[2] = 2;
    (*de)[3] = 0; (*de)[4] = 2; (*de)[5] = 3;
    geom->addPrimitiveSet(de.get());
    return geom.release();
}

static bool hasTangentAttr(osg::Geometry* geom)
{
    if (!geom) return false;
    osg::Vec4Array* ga = dynamic_cast<osg::Vec4Array*>(geom->getVertexAttribArray(6));
    return ga != NULL && geom->getVertexAttribBinding(6) == osg::Geometry::BIND_PER_VERTEX;
}

static bool hasFourVertices(osg::Geometry* geom)
{
    osg::Vec3Array* va = geom ? dynamic_cast<osg::Vec3Array*>(geom->getVertexArray()) : NULL;
    return va != NULL && va->size() == 4;
}

static bool containsMot1(const std::string& data, size_t* offset = NULL)
{
    for (size_t i = 0; i + 4 <= data.size(); ++i)
    {
        if (data[i] == kMot1Bytes[0] && data[i + 1] == kMot1Bytes[1] &&
            data[i + 2] == kMot1Bytes[2] && data[i + 3] == kMot1Bytes[3])
        {
            if (offset) *offset = i;
            return true;
        }
    }
    return false;
}

// Check that each decoded vertex carries the tangent of the matching source position. Positions
// are only used to pair vertices, so this works even if an encoder reorders them (Draco does).
static bool checkTangentMapping(osg::Geometry* geom, double eps, double posEps)
{
    if (!hasTangentAttr(geom)) return false;
    osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
    osg::Vec4Array* ga = dynamic_cast<osg::Vec4Array*>(geom->getVertexAttribArray(6));
    if (!va || !ga || va->size() != 4 || ga->size() != 4) return false;
    for (size_t i = 0; i < va->size(); ++i)
    {
        int best = -1; float bestD = 1e9f;
        for (size_t j = 0; j < 4; ++j)
        {
            float d = ((*va)[i] - kPositions[j]).length();
            if (d < bestD) { bestD = d; best = (int)j; }
        }
        if (best < 0 || bestD > (float)posEps) return false;
        for (int k = 0; k < 4; ++k)
            if (std::fabs((*ga)[i][k] - kTangents[best][k]) > eps) return false;
    }
    return true;
}

static bool checkTangentSet(osg::Geometry* geom, double eps)
{
    if (!hasTangentAttr(geom)) return false;
    osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
    osg::Vec4Array* ga = dynamic_cast<osg::Vec4Array*>(geom->getVertexAttribArray(6));
    if (!va || !ga || va->size() != 4 || ga->size() != 4) return false;
    bool used[4] = { false, false, false, false };
    for (size_t i = 0; i < ga->size(); ++i)
    {
        int match = -1;
        for (int j = 0; j < 4; ++j)
        {
            if (used[j]) continue;
            if (((*ga)[i] - kTangents[j]).length() <= (float)eps) { match = j; break; }
        }
        if (match < 0) return false;
        used[match] = true;
    }
    return used[0] && used[1] && used[2] && used[3];
}

static osg::Geometry* findFirstGeometry(osg::Node* node)
{
    struct Collector : public osg::NodeVisitor
    {
        osg::ref_ptr<osg::Geometry> geom;
        Collector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}
        virtual void apply(osg::Geode& geode)
        {
            for (unsigned int i = 0; i < geode.getNumDrawables() && !geom.valid(); ++i)
                geom = dynamic_cast<osg::Geometry*>(geode.getDrawable(i));
            traverse(geode);
        }
    } collector;
    if (node) node->accept(collector);
    return collector.geom.release();
}

static std::string readFileBytes(const std::string& file)
{
    std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
    if (!in) return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static osg::Geometry* decodeMeshopt(const std::string& bytes)
{
    MeshOptimizer mo;
    std::stringstream ss(bytes, std::ios::in | std::ios::binary);
    return mo.decodeData(ss);
}

static void testMeshOptimizer(osgVerse::Test::Context& ctx)
{
    osg::ref_ptr<osg::Geometry> src = createGeometry(true);

    // Default: off, output contains no MOT1 trailer and decodes to a geometry without attribute 6
    {
        MeshOptimizer mo;
        ctx.check(!mo.getEncodeTangents(), "MeshOptimizer: tangents are disabled by default");
        std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
        bool ok = mo.encodeData(ss, src.get());
        ctx.check(ok, "MeshOptimizer: default encode succeeds");
        std::string bytes = ss.str();
        ctx.check(!containsMot1(bytes), "MeshOptimizer: default output has no MOT1 trailer");

        osg::ref_ptr<osg::Geometry> out = decodeMeshopt(bytes);
        ctx.check(out.valid() && hasFourVertices(out.get()),
                  "MeshOptimizer: default output decodes to the original vertices");
        ctx.check(out.valid() && !hasTangentAttr(out.get()),
                  "MeshOptimizer: default output decodes without tangent attribute");
    }

    // Enabled: MOT1 trailer is appended after a complete old-format stream
    {
        MeshOptimizer mo; mo.setEncodeTangents(true);
        ctx.check(mo.getEncodeTangents(), "MeshOptimizer: setEncodeTangents(true) is reflected by getter");
        std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
        bool ok = mo.encodeData(ss, src.get());
        ctx.check(ok, "MeshOptimizer: tangent encode succeeds");
        std::string bytes = ss.str();
        size_t mot1Pos = 0;
        ctx.check(containsMot1(bytes, &mot1Pos), "MeshOptimizer: enabled output has a MOT1 trailer");

        // Reading only the old-format prefix must still succeed (backward compatibility)
        std::string oldPrefix = bytes.substr(0, mot1Pos);
        osg::ref_ptr<osg::Geometry> oldOut = decodeMeshopt(oldPrefix);
        ctx.check(oldOut.valid() && hasFourVertices(oldOut.get()) && !hasTangentAttr(oldOut.get()),
                  "MeshOptimizer: stream truncated before MOT1 still decodes as old format");

        osg::ref_ptr<osg::Geometry> out = decodeMeshopt(bytes);
        ctx.check(out.valid(), "MeshOptimizer: tangent output decodes");
        ctx.check(checkTangentMapping(out.get(), 1e-6, 1e-3),
                  "MeshOptimizer: tangent attribute is restored losslessly");
    }

    // optimize() remaps tangents together with positions
    {
        osg::ref_ptr<osg::Geometry> opt = createGeometry(true);
        MeshOptimizer mo;
        ctx.check(mo.optimize(opt.get()), "MeshOptimizer: optimize() succeeds with tangents");
        ctx.check(checkTangentMapping(opt.get(), 1e-6, 1e-3),
                  "MeshOptimizer: optimize() keeps tangents paired with their vertices");
    }
}

static void testDraco(osgVerse::Test::Context& ctx, bool& available)
{
    osg::ref_ptr<osg::Geometry> src = createGeometry(true);
    available = false;

    // Default: off
    {
        DracoProcessor dp;
        ctx.check(!dp.getEncodeTangents(), "DracoProcessor: tangents are disabled by default");
        std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
        if (!dp.encodeDracoData(ss, src.get()))
        {
            ctx.note("Draco backend unavailable; skipping Draco tangent checks");
            return;
        }
        available = true;
        std::string bytes = ss.str();
        std::stringstream in(bytes, std::ios::in | std::ios::binary);
        osg::ref_ptr<osg::Geometry> out = dp.decodeDracoData(in);
        ctx.check(out.valid() && hasFourVertices(out.get()),
                  "DracoProcessor: default output decodes to the original vertices");
        ctx.check(out.valid() && !hasTangentAttr(out.get()),
                  "DracoProcessor: default output decodes without tangent attribute");
    }

    // Enabled: generic lossless attribute round trip
    {
        DracoProcessor dp; dp.setEncodeTangents(true);
        ctx.check(dp.getEncodeTangents(), "DracoProcessor: setEncodeTangents(true) is reflected by getter");
        std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
        bool ok = dp.encodeDracoData(ss, src.get());
        ctx.check(ok, "DracoProcessor: tangent encode succeeds");
        std::string bytes = ss.str();
        std::stringstream in(bytes, std::ios::in | std::ios::binary);
        osg::ref_ptr<osg::Geometry> out = dp.decodeDracoData(in);
        ctx.check(out.valid(), "DracoProcessor: tangent output decodes");
        ctx.check(checkTangentMapping(out.get(), 1e-4, 0.05),
                  "DracoProcessor: tangent attribute is restored losslessly");
    }
}

static void testGLTF(osgVerse::Test::Context& ctx)
{
    osg::ref_ptr<osg::Group> scene = new osg::Group;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(createGeometry(true));
    scene->addChild(geode.get());

    // Default: no TANGENT is written and none is read back
    {
        std::string file = ctx.output("tangent_default.glb");
        ctx.check(osgDB::writeNodeFile(*scene, file), "GLTF: default write succeeds");
        std::string bytes = readFileBytes(file);
        ctx.check(bytes.find("TANGENT") == std::string::npos, "GLTF: default output has no TANGENT");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(geom.valid() && hasFourVertices(geom.get()),
                  "GLTF: default round trip loads the geometry");
        ctx.check(!hasTangentAttr(geom.get()),
                  "GLTF: default round trip has no tangent attribute");
    }

    // Enabled via IncludeTangents option, uncompressed
    {
        std::string file = ctx.output("tangent_include.glb");
        osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("IncludeTangents=1");
        ctx.check(osgDB::writeNodeFile(*scene, file, opt.get()), "GLTF: IncludeTangents write succeeds");
        std::string bytes = readFileBytes(file);
        ctx.check(bytes.find("TANGENT") != std::string::npos, "GLTF: enabled output contains TANGENT");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(checkTangentSet(geom.get(), 1e-5),
                  "GLTF: TANGENT round trips through the ascii/binary reader");
    }

    // Enabled via MeshOptTangents together with EXT_meshopt_compression
    {
        std::string file = ctx.output("tangent_meshopt.glb");
        osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("MeshOptCompression=1 MeshOptTangents=1");
        ctx.check(osgDB::writeNodeFile(*scene, file, opt.get()), "GLTF: meshopt tangent write succeeds");
        std::string bytes = readFileBytes(file);
        ctx.check(bytes.find("TANGENT") != std::string::npos &&
                  bytes.find("EXT_meshopt_compression") != std::string::npos,
                  "GLTF: meshopt output declares TANGENT and EXT_meshopt_compression");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(checkTangentSet(geom.get(), 1e-5),
                  "GLTF: meshopt-compressed TANGENT round trips losslessly");
    }
}

static void testMeshOptWrapper(osgVerse::Test::Context& ctx)
{
    osg::ref_ptr<osg::Group> scene = new osg::Group;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(new osgVerse::MeshOptGeometry(*createGeometry(true)));
    scene->addChild(geode.get());

    // Default: no tangent in the compressed blob
    {
        std::string file = ctx.output("tangent_wrapper_default.osgb");
        ctx.check(osgDB::writeNodeFile(*scene, file), "MeshOptGeometry: default osgb write succeeds");
        ctx.check(!containsMot1(readFileBytes(file)),
                  "MeshOptGeometry: default osgb has no MOT1 trailer");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(geom.valid() && hasFourVertices(geom.get()),
                  "MeshOptGeometry: default osgb round trip loads the geometry");
        ctx.check(!hasTangentAttr(geom.get()),
                  "MeshOptGeometry: default osgb round trip has no tangent attribute");
    }

    // Option string
    {
        std::string file = ctx.output("tangent_wrapper_option.osgb");
        osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("MeshOptTangents=1");
        ctx.check(osgDB::writeNodeFile(*scene, file, opt.get()),
                  "MeshOptGeometry: MeshOptTangents option write succeeds");
        ctx.check(containsMot1(readFileBytes(file)),
                  "MeshOptGeometry: option-enabled osgb has a MOT1 trailer");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(checkTangentMapping(geom.get(), 1e-6, 1e-3),
                  "MeshOptGeometry: option-enabled osgb restores tangents");
    }

    // Class flag
    {
        osgVerse::setEncodingMeshOptFlag(osgVerse::MESH_OPT_TANGENTS, 1);
        std::string file = ctx.output("tangent_wrapper_flag.osgb");
        ctx.check(osgDB::writeNodeFile(*scene, file), "MeshOptGeometry: flag write succeeds");
        osgVerse::setEncodingMeshOptFlag(osgVerse::MESH_OPT_TANGENTS, 0);
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(checkTangentMapping(geom.get(), 1e-6, 1e-3),
                  "MeshOptGeometry: MESH_OPT_TANGENTS flag restores tangents");
    }
}

static void testDracoWrapper(osgVerse::Test::Context& ctx, bool available)
{
    if (!available) return;
    osg::ref_ptr<osg::Group> scene = new osg::Group;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(new osgVerse::DracoGeometry(*createGeometry(true)));
    scene->addChild(geode.get());

    // Default: off
    {
        std::string file = ctx.output("tangent_draco_default.osgb");
        ctx.check(osgDB::writeNodeFile(*scene, file), "DracoGeometry: default osgb write succeeds");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(geom.valid() && hasFourVertices(geom.get()),
                  "DracoGeometry: default osgb round trip loads the geometry");
        ctx.check(!hasTangentAttr(geom.get()),
                  "DracoGeometry: default osgb round trip has no tangent attribute");
    }

    // Option string
    {
        std::string file = ctx.output("tangent_draco_option.osgb");
        osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("DracoTangents=1");
        ctx.check(osgDB::writeNodeFile(*scene, file, opt.get()),
                  "DracoGeometry: DracoTangents option write succeeds");
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(checkTangentMapping(geom.get(), 1e-4, 0.05),
                  "DracoGeometry: option-enabled osgb restores tangents");
    }

    // Class flag
    {
        osgVerse::setEncodingDracoFlag(osgVerse::TANGENT__QUANTIZATION, 1);
        std::string file = ctx.output("tangent_draco_flag.osgb");
        ctx.check(osgDB::writeNodeFile(*scene, file), "DracoGeometry: flag write succeeds");
        osgVerse::setEncodingDracoFlag(osgVerse::TANGENT__QUANTIZATION, 0);
        osg::ref_ptr<osg::Node> loaded = osgDB::readNodeFile(file);
        osg::ref_ptr<osg::Geometry> geom = findFirstGeometry(loaded.get());
        ctx.check(checkTangentMapping(geom.get(), 1e-4, 0.05),
                  "DracoGeometry: TANGENT__QUANTIZATION flag restores tangents");
    }
}

int main(int argc, char** argv)
{
    // NoParameters: disable automatic tangent creation on read so the checks below observe
    // exactly what the files contain rather than tangents synthesized by the file callback.
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters(osgVerse::NoParameters));
    osgVerse::updateOsgBinaryWrappers();
    osgVerse::Test::Context ctx("tangent_compression");
    ctx.parse(arguments);

    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    bool dracoAvailable = false;
    testMeshOptimizer(ctx);
    testDraco(ctx, dracoAvailable);
    testGLTF(ctx);
    testMeshOptWrapper(ctx);
    testDracoWrapper(ctx, dracoAvailable);

    std::cout << (ctx.failures() == 0 ? "All tangent compression checks passed.\n"
                                      : "Some tangent compression checks failed.\n");
    return ctx.finish();
}
