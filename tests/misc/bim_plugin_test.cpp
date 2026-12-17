/* bim_plugin_test.cpp -- headless regression test for plugins/osgdb_bim against the
   helpers/bim_reader submodule fixtures: new Fragments cell options, recent DWG CAD
   decoders and DWG R12/R2000/R2004 writer option wiring. No GL context is required. */
#include <osg/Geode>
#include <osg/Group>
#include <osg/LOD>
#include <osg/NodeVisitor>
#include <osg/UserDataContainer>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include <bim/BimScene.h>
#include <pipeline/Global.h>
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

static std::string cellCount(const osg::Node& node)
{
    const bim::ModelInfoObject* info = findBimUser<bim::ModelInfoObject>(&node);
    if (!info) return std::string();
    std::map<std::string, std::string>::const_iterator it = info->info.extra.find("fragments.cells");
    return it == info->info.extra.end() ? std::string() : it->second;
}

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

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::Test::Context ctx("bim_plugin");
    ctx.parse(arguments);
    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    testFragmentsOptions(ctx);
    testNewCadDecoders(ctx);
    testDwgWriterOptions(ctx);

    std::cout << (ctx.failures() == 0 ? "All BIM plugin checks passed.\n"
                                      : "Some BIM plugin checks failed.\n");
    return ctx.finish();
}
