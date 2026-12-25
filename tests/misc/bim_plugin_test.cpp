/* bim_plugin_test.cpp -- headless regression test for plugins/osgdb_bim against the
   helpers/bim_reader submodule fixtures: new Fragments cell options, recent DWG CAD
   decoders and DWG R12/R2000/R2004 writer option wiring. No GL context is required. */
#include <osg/Geode>
#include <osg/Group>
#include <osg/LOD>
#include <osg/NodeVisitor>
#include <osg/Version>
#include <osg/UserDataContainer>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <ghc/filesystem.hpp>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include <bim/BimScene.h>
#include <pipeline/Global.h>
#include <pipeline/Pipeline.h>
#include <readerwriter/Utilities.h>

using namespace osgVerse;

#ifndef VERSE_BIM_TEST_DATA_DIR
#   error "VERSE_BIM_TEST_DATA_DIR must point to helpers/bim_reader/tests/data"
#endif

template <typename T>
static const T* findBimUser(const osg::Node* node)
{
    if (!node) return NULL;
    const osg::UserDataContainer* container = node->getUserDataContainer();
    if (!container) return NULL;
    for (unsigned int i = 0; i < container->getNumUserObjects(); ++i)
    {
        const osg::Object* object = container->getUserObject(i);
        if (const T* typed = dynamic_cast<const T*>(object)) return typed;
    }
    return NULL;
}

struct BimCollector : public osg::NodeVisitor
{
    BimCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}

    virtual void apply(osg::Node& node)
    {
        if (const bim::ElementInfoObject* element = findBimUser<bim::ElementInfoObject>(&node))
        {
            elements.push_back(element);
            nodes.push_back(&node);
        }
        if (const bim::PropertySetObject* properties = findBimUser<bim::PropertySetObject>(&node))
            propertysets.push_back(properties);
        if (const bim::TextObject* texts = findBimUser<bim::TextObject>(&node))
            textsets.push_back(texts);
        traverse(node);
    }

    std::vector<const bim::ElementInfoObject*> elements;
    std::vector<const osg::Node*> nodes;
    std::vector<const bim::PropertySetObject*> propertysets;
    std::vector<const bim::TextObject*> textsets;
};

struct LodCounter : public osg::NodeVisitor
{
    LodCounter() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), count(0) {}
    virtual void apply(osg::LOD& lod) { ++count; traverse(lod); }
    int count;
};

static std::string fixture(const std::string& name)
{ return std::string(VERSE_BIM_TEST_DATA_DIR) + "/" + name; }

static std::string extraValue(const osg::Node& node, const char* key)
{
    const bim::ModelInfoObject* info = findBimUser<bim::ModelInfoObject>(&node);
    if (!info) return std::string();
    std::map<std::string, std::string>::const_iterator it = info->info.extra.find(key);
    return it == info->info.extra.end() ? std::string() : it->second;
}

static std::string cellCount(const osg::Node& node)
{ return extraValue(node, "fragments.cells"); }

static int toInt(const std::string& text)
{ return text.empty() ? -1 : atoi(text.c_str()); }

static std::string readHeader(const std::string& file, size_t size = 6)
{
    std::ifstream in(file.c_str(), std::ios::binary);
    std::string header(size, '\0');
    if (!in.read(&header[0], (std::streamsize)size)) return std::string();
    return header;
}

static void testFragmentsOptions(osgVerse::Test::Context& ctx)
{
    const std::string file = fixture("sample.frag");
    osg::ref_ptr<osg::Node> base = osgDB::readNodeFile(file);
    ctx.check(base.valid(), "Fragments: sample.frag reads through the plugin");
    if (!base.valid()) return;

    BimCollector baseCollector; base->accept(baseCollector);
    ctx.check((int)baseCollector.elements.size() > 0 && !cellCount(*base).empty(),
              "Fragments: model info exposes fragments.cells");
    ctx.check(toInt(cellCount(*base)) == 0,
              "Fragments: default automatic cell size produces no cells for the small fixture");

    // Every element node keeps MetadataJSON even when cell grouping reparents it
    bool metadataOk = !baseCollector.nodes.empty();
    for (size_t i = 0; i < baseCollector.nodes.size() && metadataOk; ++i)
    {
        std::string json;
        if (!baseCollector.nodes[i]->getUserValue("MetadataJSON", json) || json.empty())
            metadataOk = false;
    }
    ctx.check(metadataOk, "Fragments: element MetadataJSON survives cell scheduling");

    osg::ref_ptr<osgDB::Options> disabled = new osgDB::Options("FragmentsCellSize=-1");
    osg::ref_ptr<osg::Node> noCells = osgDB::readNodeFile(file, disabled.get());
    ctx.check(noCells.valid() && toInt(cellCount(*noCells)) == 0,
              "Fragments: FragmentsCellSize=-1 disables cell grouping");
    LodCounter noLods; if (noCells.valid()) noCells->accept(noLods);
    ctx.check(noLods.count == 0, "Fragments: disabled cell grouping creates no LOD nodes");

    osg::ref_ptr<osgDB::Options> cells = new osgDB::Options("FragmentsCellSize=1");
    osg::ref_ptr<osg::Node> cellNode = osgDB::readNodeFile(file, cells.get());
    ctx.check(cellNode.valid() && toInt(cellCount(*cellNode)) > 0,
              "Fragments: FragmentsCellSize=1 creates cells");
    if (cellNode.valid())
    {
        BimCollector cellCollector; cellNode->accept(cellCollector);
        ctx.check(cellCollector.elements.size() == baseCollector.elements.size(),
                  "Fragments: cell grouping preserves the element count");
    }

    osg::ref_ptr<osgDB::Options> lodCells = new osgDB::Options("FragmentsCellSize=1 FragmentsCellDistance=10");
    osg::ref_ptr<osg::Node> lodNode = osgDB::readNodeFile(file, lodCells.get());
    ctx.check(lodNode.valid() && toInt(cellCount(*lodNode)) > 0,
              "Fragments: cell size works together with distance option");
    LodCounter lodCounter; if (lodNode.valid()) lodNode->accept(lodCounter);
    ctx.check(lodCounter.count > 0, "Fragments: FragmentsCellDistance>0 creates osg::LOD cells");
}

struct BatchCollector : public osg::NodeVisitor
{
    BatchCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), batches(0), instances(0),
                       hiddenParts(0), badPrimitives(0) {}

    virtual void apply(osg::Node& node)
    {
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
        const osg::Geometry* geometry = node.asGeometry();
        if (geometry && geometry->getName() == "fragment_instanced_batch")
            collectBatch(*geometry);
#else
        if (const osg::Geode* geode = node.asGeode())
            for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
                if (const osg::Drawable* d = geode->getDrawable(i))
                    if (const osg::Geometry* geometry = d->asGeometry())
                        if (geometry->getName() == "fragment_instanced_batch")
                            collectBatch(*geometry);
#endif
        traverse(node);
    }

    void collectBatch(const osg::Geometry& geometry)
    {
        ++batches;
        osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
        const int slotT = inst ? inst->getSlot(0) : -1;
        const int slotR = inst ? inst->getSlot(1) : -1;
        const int slotS = inst ? inst->getSlot(2) : -1;
        const osg::Array* tArr = geometry.getVertexAttribArray(slotT);
        const osg::Array* rArr = geometry.getVertexAttribArray(slotR);
        const osg::Array* sArr = geometry.getVertexAttribArray(slotS);
        if (!tArr || !rArr || !sArr || tArr->getBinding() != osg::Array::BIND_PER_VERTEX)
        {
            ++badPrimitives; return;
        }
        int count = -1;
        for (unsigned int i = 0; i < geometry.getNumPrimitiveSets(); ++i)
        {
            const osg::PrimitiveSet* ps = geometry.getPrimitiveSet(i);
            if (!ps) continue;
            if (count < 0) count = ps->getNumInstances();
            else if (count != ps->getNumInstances()) ++badPrimitives;
            if (ps->getNumInstances() != (int)tArr->getNumElements()) ++badPrimitives;
        }
        if (count <= 1) ++badPrimitives;
        else instances += (size_t)count;
    }

    size_t batches, instances, hiddenParts, badPrimitives;
};

static size_t countHiddenParts(const osg::Node* node)
{
    if (!node) return 0;
    size_t count = 0;
    const osg::MatrixTransform* mt = dynamic_cast<const osg::MatrixTransform*>(node);
    if (mt && mt->getName() == "part" && mt->getNodeMask() == 0) ++count;
    const osg::Group* group = node->asGroup();
    if (group)
        for (unsigned int i = 0; i < group->getNumChildren(); ++i)
            count += countHiddenParts(group->getChild(i));
    return count;
}

static void testFragmentsInstancing(osgVerse::Test::Context& ctx)
{
    const std::string file = fixture("sample.frag");
    osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("FragmentsInstancing=1");

    // With pipeline instancing disabled the plugin must keep the standard A scene
    osgVerse::InstancingData::instance()->setFlag(osgVerse::Instancing_None);
    osg::ref_ptr<osg::Node> fallback = osgDB::readNodeFile(file, opt.get());
    ctx.check(fallback.valid() && extraValue(*fallback, "fragments.instancing.valid") == "0",
              "Fragments instancing: disabled pipeline instancing falls back to the standard scene");

    osgVerse::InstancingData::instance()->setFlag(osgVerse::Instancing_Pipeline);
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file, opt.get());
    ctx.check(node.valid() && extraValue(*node, "fragments.instancing.valid") == "1",
              "Fragments instancing: enabled option builds the instanced layer");
    if (node.valid())
    {
        BimCollector elements; node->accept(elements);
        BatchCollector batches; node->accept(batches);
        const int reportedBatches = toInt(extraValue(*node, "fragments.instancing.batches"));
        const int reportedInstances = toInt(extraValue(*node, "fragments.instancing.instances"));
        const size_t hiddenParts = countHiddenParts(node.get());
        ctx.check(reportedBatches > 0 && batches.batches == (size_t)reportedBatches,
                  "Fragments instancing: batch geometries match reported batch count");
        ctx.check(batches.instances == (size_t)reportedInstances && batches.instances > 0,
                  "Fragments instancing: per-instance attributes and numInstances match reported count");
        ctx.check(batches.badPrimitives == 0,
                  "Fragments instancing: every batch primitive uses the same instance count");
        ctx.check(hiddenParts == (size_t)toInt(extraValue(*node, "fragments.instancing.hiddenParts")) &&
                  hiddenParts > 0,
                  "Fragments instancing: merged part nodes are hidden behind the batches");
        ctx.check(elements.elements.size() > 0,
                  "Fragments instancing: semantic element nodes stay in the scene graph");
    }
    osgVerse::InstancingData::instance()->setFlag(osgVerse::Instancing_None);
}

static void testFragmentsGpuDriven(osgVerse::Test::Context& ctx)
{
    const std::string file = fixture("sample.frag");
    osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("FragmentsGpuDriven=1");
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file, opt.get());
    ctx.check(node.valid() && extraValue(*node, "fragments.gpuDriven.valid") == "1",
              "Fragments GPU-driven: builds the GPU layer for sample.frag");
    if (node.valid())
    {
        BimCollector elements; node->accept(elements);
        const int batches = toInt(extraValue(*node, "fragments.gpuDriven.batches"));
        const int instances = toInt(extraValue(*node, "fragments.gpuDriven.instances"));
        const int groups = toInt(extraValue(*node, "fragments.gpuDriven.groups"));
        const int parts = toInt(extraValue(*node, "fragments.gpuDriven.parts"));
        const size_t hidden = countHiddenParts(node.get());
        ctx.check(batches > 0 && instances == 308 && groups > 0,
                  "Fragments GPU-driven: batches/instances/groups cover the fixture parts");
        ctx.check(parts > 0 && hidden == (size_t)parts,
                  "Fragments GPU-driven: merged part nodes are hidden behind the GPU drawables");
        ctx.check(elements.elements.size() == 93,
                  "Fragments GPU-driven: semantic element nodes stay in the scene graph");
    }

    osg::ref_ptr<osgDB::Options> noCull =
        new osgDB::Options("FragmentsGpuDriven=1 FragmentsGpuCulling=0");
    osg::ref_ptr<osg::Node> noCullNode = osgDB::readNodeFile(file, noCull.get());
    ctx.check(noCullNode.valid() && extraValue(*noCullNode, "fragments.gpuDriven.valid") == "1",
              "Fragments GPU-driven: FragmentsGpuCulling=0 is accepted");
}

static void testFragmentsWriteAndAutoConvert(osgVerse::Test::Context& ctx)
{
    const std::string sourceFile = fixture("sample.nwc");
    osg::ref_ptr<osg::Node> direct = osgDB::readNodeFile(sourceFile);
    ctx.check(direct.valid(), "Fragments write: sample.nwc reads directly");
    if (!direct.valid()) return;
    BimCollector directElements; direct->accept(directElements);
    ctx.check(!directElements.elements.empty(), "Fragments write: sample.nwc has elements");

    std::string writePath = ctx.output("bim_write_from_nwc.frag");
    osgDB::writeNodeFile(*direct, writePath + ".verse_bim");
    std::string writeHeader = readHeader(writePath, 2);
    ctx.check(writeHeader.size() == 2 && (unsigned char)writeHeader[0] == 0x78,
              "Fragments write: plugin writes compressed .frag from an OSG node");
    osg::ref_ptr<osg::Node> round = osgDB::readNodeFile(writePath);
    ctx.check(round.valid(), "Fragments write: written .frag reads back through the plugin");
    if (round.valid())
    {
        BimCollector roundElements; round->accept(roundElements);
        ctx.check(roundElements.elements.size() == directElements.elements.size(),
                  "Fragments write: round-trip preserves the element count");
    }

    std::string rawPath = ctx.output("bim_write_raw.frag");
    osg::ref_ptr<osgDB::Options> rawOption = new osgDB::Options("FragmentsCompress=0");
    osgDB::writeNodeFile(*direct, rawPath + ".verse_bim", rawOption.get());
    std::string rawHeader = readHeader(rawPath, 8);
    ctx.check(rawHeader.size() == 8 && rawHeader.compare(4, 4, "0001") == 0,
              "Fragments write: FragmentsCompress=0 writes raw FlatBuffers with identifier 0001");

    const std::string cacheDir = ctx.outputDir() + "/frag_cache";
    std::error_code cacheError;
    ghc::filesystem::remove_all(cacheDir, cacheError);
    const std::string optionText = "FragmentsAutoConvert=1 FragmentsCacheDir=" + cacheDir;
    osg::ref_ptr<osgDB::Options> autoOption = new osgDB::Options(optionText.c_str());
    osg::ref_ptr<osg::Node> converted = osgDB::readNodeFile(sourceFile, autoOption.get());
    ctx.check(converted.valid(), "Fragments auto-convert: sample.nwc reads through conversion");
    if (!converted.valid()) return;
    ctx.check(extraValue(*converted, "fragments.autoConvert") == "1",
              "Fragments auto-convert: model info marks the converted scene");
    ctx.check(extraValue(*converted, "fragments.autoConvert.sourceFormat") == "NWC",
              "Fragments auto-convert: source format is recorded as NWC");
    ctx.check(extraValue(*converted, "fragments.autoConvert.cache") == "written",
              "Fragments auto-convert: first load writes a .frag cache");
    const std::string cachePath = extraValue(*converted, "fragments.autoConvert.cachePath");
    ctx.check(!cachePath.empty() && readHeader(cachePath, 2).size() == 2,
              "Fragments auto-convert: cache file exists and is readable");

    BimCollector convertedElements; converted->accept(convertedElements);
    ctx.check(convertedElements.elements.size() == directElements.elements.size(),
              "Fragments auto-convert: converted scene keeps the element count");
    ctx.check(!extraValue(*converted, "fragments.cells").empty(),
              "Fragments auto-convert: scene exposes Fragments cell stats");

    osg::ref_ptr<osg::Node> cached = osgDB::readNodeFile(sourceFile, autoOption.get());
    ctx.check(cached.valid() && extraValue(*cached, "fragments.autoConvert.cache") == "hit",
              "Fragments auto-convert: second load reuses the cached .frag");
    if (cached.valid())
    {
        BimCollector cachedElements; cached->accept(cachedElements);
        ctx.check(cachedElements.elements.size() == convertedElements.elements.size(),
                  "Fragments auto-convert: cached scene matches the converted element count");
    }

    // A geometry-less RVT fixture must keep its direct (property-only) scene:
    // conversion is skipped when the source scene has no triangles.
    osg::ref_ptr<osg::Node> rvt = osgDB::readNodeFile(fixture("sample.rvt"), autoOption.get());
    ctx.check(rvt.valid() && extraValue(*rvt, "fragments.autoConvert").empty(),
              "Fragments auto-convert: geometry-less RVT keeps the direct scene");
}

static void testNewCadDecoders(osgVerse::Test::Context& ctx)
{
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fixture("sample-polyface.dwg"));
        BimCollector collector; if (node.valid()) node->accept(collector);
        ctx.check(node.valid() && collector.elements.size() == 2,
                  "DWG: POLYLINE_PFACE/MESH fixture reads 2 elements");
    }
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fixture("sample-mleader-2000.dwg"));
        BimCollector collector; if (node.valid()) node->accept(collector);
        bool hasLeaderText = false;
        for (size_t i = 0; i < collector.textsets.size(); ++i)
            for (size_t j = 0; j < collector.textsets[i]->texts.size(); ++j)
                if (collector.textsets[i]->texts[j].value == "Leader note") hasLeaderText = true;
        ctx.check(node.valid() && collector.elements.size() == 1 && hasLeaderText,
                  "DWG: MULTILEADER decodes leader geometry and embedded text");
    }
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fixture("sample-mline-2004.dwg"));
        BimCollector collector; if (node.valid()) node->accept(collector);
        ctx.check(node.valid() && collector.elements.size() == 1,
                  "DWG: MLINE/MLINESTYLE fixture reads 1 element");
    }
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fixture("sample-xdata-2000.dwg"));
        BimCollector collector; if (node.valid()) node->accept(collector);
        bool xdataOk = false;
        for (size_t i = 0; i < collector.propertysets.size() && !xdataOk; ++i)
        {
            const bim::PropertyTable& table = collector.propertysets[i]->table;
            for (const bim::PropertySet& set : table.sets())
                if (set.name == "XDATA MYAPP") xdataOk = set.properties.size() == 5;
        }
        ctx.check(node.valid() && xdataOk,
                  "DWG: EED/XDATA decodes the XDATA MYAPP property set");
    }
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fixture("sample-mattrib-2018.dwg"));
        BimCollector collector; if (node.valid()) node->accept(collector);
        bool multiline = false;
        for (size_t i = 0; i < collector.textsets.size(); ++i)
            for (size_t j = 0; j < collector.textsets[i]->texts.size(); ++j)
                if (collector.textsets[i]->texts[j].value.find('\n') != std::string::npos)
                    multiline = true;
        ctx.check(node.valid() && collector.elements.size() == 2 && multiline,
                  "DWG: R2018 multiline ATTRIB/ATTDEF text is decoded");
    }
}

static void testDwgWriterOptions(osgVerse::Test::Context& ctx)
{
    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(fixture("sample-viewport.dwg"));
    ctx.check(node.valid(), "DWG writer: sample-viewport.dwg reads back");
    if (!node.valid()) return;

    struct VersionCase { const char* option; const char* magic; const char* tag; const char* name; };
    const VersionCase cases[3] = {
        { "", "AC1009", "r12", "default R12" },
        { "DwgVersion=R2000", "AC1015", "r2000", "DwgVersion=R2000" },
        { "DwgVersion=R2004", "AC1018", "r2004", "DwgVersion=R2004" }
    };
    for (int i = 0; i < 3; ++i)
    {
        // The pseudo extension routes to the plugin; it strips ".verse_bim" and writes <real>.
        std::string real = ctx.output(std::string("bim_write_") + cases[i].tag + ".dwg");
        std::string pseudo = real + ".verse_bim";
        osg::ref_ptr<osgDB::Options> opt = cases[i].option[0] ? new osgDB::Options(cases[i].option) : NULL;
        bool saved = osgDB::writeNodeFile(*node, pseudo, opt.get());
        ctx.check(saved, std::string("DWG writer: ") + cases[i].name + " write succeeds");
        ctx.check(readHeader(real) == cases[i].magic,
                  std::string("DWG writer: ") + cases[i].name + " produces " + cases[i].magic + " header");
        if (saved && i > 0)
        {
            osg::ref_ptr<osg::Node> roundTrip = osgDB::readNodeFile(real);
            ctx.check(roundTrip.valid(), std::string("DWG writer: ") + cases[i].name + " output reads back");
        }
    }

    std::string bad = ctx.output("bim_write_bad.dwg.verse_bim");
    osg::ref_ptr<osgDB::Options> badOpt = new osgDB::Options("DwgVersion=R99");
    ctx.check(!osgDB::writeNodeFile(*node, bad, badOpt.get()),
              "DWG writer: unknown DwgVersion is rejected");
}

static void testRvmVuePlugin(osgVerse::Test::Context& ctx)
{
    // Minimal AVEVA RVM: one CNTB group with one Box primitive.
    struct Chunk { const char* tag; std::vector<uint8_t> body; };
    std::vector<Chunk> chunks;
    auto beginChunk = [&](const char* tag) { chunks.push_back(Chunk{tag, {}}); return &chunks.back().body; };
    auto p32 = [](std::vector<uint8_t>& body, uint32_t v) {
        body.push_back((uint8_t)(v >> 24)); body.push_back((uint8_t)(v >> 16));
        body.push_back((uint8_t)(v >> 8)); body.push_back((uint8_t)v);
    };
    auto pf32 = [&](std::vector<uint8_t>& body, float v) { uint32_t b = 0; memcpy(&b, &v, 4); p32(body, b); };
    auto pstr = [&](std::vector<uint8_t>& body, const char* text) {
        size_t len = strlen(text); uint32_t words = (uint32_t)std::max<size_t>(1, (len + 4) / 4);
        p32(body, words); size_t s = body.size(); body.resize(s + words * 4, 0);
        memcpy(&body[s], text, len);
    };
    {
        std::vector<uint8_t>* b = beginChunk("HEAD");
        p32(*b, 2); pstr(*b, "test"); pstr(*b, ""); pstr(*b, ""); pstr(*b, ""); pstr(*b, "UTF-8");
        b = beginChunk("MODL");
        p32(*b, 1); pstr(*b, "TESTPROJ"); pstr(*b, "/TESTMODEL");
        b = beginChunk("CNTB");
        p32(*b, 2); pstr(*b, "/TEST"); pf32(*b, 0); pf32(*b, 0); pf32(*b, 0); p32(*b, 2);
        b = beginChunk("PRIM");
        p32(*b, 1); p32(*b, 2);
        const float matrix[12] = {0.001f,0,0, 0,0.001f,0, 0,0,0.001f, 0,0,0};
        const float bbox[6] = {-500,-500,-500, 500,500,500};
        for (int i = 0; i < 12; ++i) pf32(*b, matrix[i]);
        for (int i = 0; i < 6; ++i) pf32(*b, bbox[i]);
        pf32(*b, 1000); pf32(*b, 1000); pf32(*b, 1000);
        b = beginChunk("CNTE");
        p32(*b, 1);
        beginChunk("END:");
    }
    std::vector<uint8_t> rvm;
    size_t rvmSize = 0;
    for (size_t i = 0; i < chunks.size(); ++i) rvmSize += 24 + chunks[i].body.size();
    rvm.assign(rvmSize, 0);
    size_t off = 0;
    auto writeU32BE = [&](size_t at, uint32_t v) {
        rvm[at] = (uint8_t)(v >> 24); rvm[at + 1] = (uint8_t)(v >> 16);
        rvm[at + 2] = (uint8_t)(v >> 8); rvm[at + 3] = (uint8_t)v;
    };
    for (size_t i = 0; i < chunks.size(); ++i)
    {
        for (int k = 0; k < 4; ++k) rvm[off + k * 4 + 3] = (uint8_t)chunks[i].tag[k];
        writeU32BE(off + 16, (uint32_t)(off + 24 + chunks[i].body.size()));
        writeU32BE(off + 20, 1);
        if (!chunks[i].body.empty()) memcpy(&rvm[off + 24], &chunks[i].body[0], chunks[i].body.size());
        off += 24 + chunks[i].body.size();
    }
    std::string rvmPath = ctx.output("plugin_sample.rvm");
    { std::ofstream out(rvmPath.c_str(), std::ios::binary); out.write((const char*)&rvm[0], (std::streamsize)rvm.size()); }
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(rvmPath);
        BimCollector collector; if (node.valid()) node->accept(collector);
        ctx.check(node.valid() && collector.elements.size() == 1 &&
                  extraValue(*node, "rvm.primitives") == "1",
                  "RVM plugin: .rvm reads 1 group / 1 primitive through osgDB");
    }

    // Minimal SmartPlant Review VUE: one 230 group with an extruded square.
    std::vector<uint8_t> vue(0x5c0 + 1536, 0);
    auto writeU32LE = [&](size_t at, uint32_t v) {
        vue[at] = (uint8_t)v; vue[at + 1] = (uint8_t)(v >> 8);
        vue[at + 2] = (uint8_t)(v >> 16); vue[at + 3] = (uint8_t)(v >> 24);
    };
    auto writeF64LE = [&](size_t at, double v) {
        uint64_t b = 0; memcpy(&b, &v, 8);
        for (int k = 0; k < 8; ++k) vue[at + k] = (uint8_t)(b >> (8 * k));
    };
    memcpy(&vue[0], "SmartPlant Review", 17);
    memcpy(&vue[0x40], "SmartPlant3D", 13);
    memcpy(&vue[0x80], "06.02.00.17", 12);
    const size_t namesTable = 0x5c0, objOff = 0x600, base = objOff + 0x70;
    const size_t blkOff = objOff + 0x90, grpOff = blkOff + 0x20, pNodeOff = grpOff + 0x170;
    const size_t primDataOff = pNodeOff + 0x20, curveDataOff = primDataOff + 0x30;
    const size_t ptsOff = curveDataOff + 0x10, countsTable = ptsOff + 120 + 16;
    const size_t nameStrOff = countsTable + 4;
    vue.resize(nameStrOff + 16, 0);
    writeU32LE(0x510, (uint32_t)vue.size());
    writeU32LE(0x558, (uint32_t)namesTable);
    writeU32LE(0x564, (uint32_t)(namesTable + 4));
    writeU32LE(0x570, (uint32_t)countsTable);
    writeU32LE(0x5bc, 1);
    writeU32LE(namesTable, (uint32_t)nameStrOff);
    writeU32LE(namesTable + 4, (uint32_t)objOff);
    memcpy(&vue[nameStrOff], "Piping", 6);
    writeU32LE(countsTable, 1);
    writeF64LE(objOff + 0x20, 1.0); writeF64LE(objOff + 0x28, 1.0); writeF64LE(objOff + 0x30, 2.0);
    writeU32LE(objOff + 0x68, 230);
    writeU32LE(objOff + 0x70, (uint32_t)blkOff);
    writeU32LE(blkOff, (uint32_t)(grpOff - base));
    for (int i = 0; i < 16; ++i)
        writeF64LE(grpOff + 0x20 + i * 8, (i == 0 || i == 5 || i == 10 || i == 15) ? 1.0 : 0.0);
    writeU32LE(grpOff + 0x168, (uint32_t)(pNodeOff - base));
    writeU32LE(pNodeOff + 4, (uint32_t)(primDataOff - base));
    writeU32LE(pNodeOff + 8, 31);
    writeF64LE(primDataOff + 16, 2.0);
    writeU32LE(primDataOff + 0x1c, 0x10000);
    writeU32LE(primDataOff + 0x20, (uint32_t)(curveDataOff - base));
    writeU32LE(primDataOff + 0x24, 4);
    writeU32LE(curveDataOff, (uint32_t)(ptsOff - base));
    writeU32LE(curveDataOff + 4, 5);
    const double pts[15] = {0,0,0, 1,0,0, 1,1,0, 0,1,0, 0,0,0};
    for (int k = 0; k < 15; ++k) writeF64LE(ptsOff + k * 8, pts[k]);
    std::string vuePath = ctx.output("plugin_sample.vue");
    { std::ofstream out(vuePath.c_str(), std::ios::binary); out.write((const char*)&vue[0], (std::streamsize)vue.size()); }
    {
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(vuePath);
        BimCollector collector; if (node.valid()) node->accept(collector);
        ctx.check(node.valid() && collector.elements.size() == 1 &&
                  extraValue(*node, "vue.objects") == "1",
                  "VUE plugin: .vue reads 1 object through osgDB");
    }
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::Test::Context ctx("bim_plugin");
    ctx.parse(arguments);
    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    testFragmentsOptions(ctx);
    testFragmentsInstancing(ctx);
    testFragmentsGpuDriven(ctx);
    testFragmentsWriteAndAutoConvert(ctx);
    testNewCadDecoders(ctx);
    testDwgWriterOptions(ctx);
    testRvmVuePlugin(ctx);

    std::cout << (ctx.failures() == 0 ? "All BIM plugin checks passed.\n"
                                      : "Some BIM plugin checks failed.\n");
    return ctx.finish();
}
