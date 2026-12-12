#include <osg/io_utils>
#include <osg/Depth>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/LineWidth>
#include <iostream>
#include <string>

#include <pipeline/NodeSelector.h>

// Headless regression test for NodeSelector's overlay state (TODO P1.0: "NodeSelector 会被物体遮挡").
// The 3D bound box / selection lines live in the auxiliary root, which is usually attached to a
// post-processing camera. They must always pass the depth test (so a selected node stays visible
// behind walls) without writing depth (so later passes are unaffected), and they must be drawn in
// a late render bin (or the full-screen post pass overwrites them).
//
// This checks the state only: it needs no GL context, so it can run in CI (label: smoke).

static int g_failures = 0;
static void check(bool ok, const char* what)
{
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << "\n";
    if (!ok) ++g_failures;
}

int main(int argc, char** argv)
{
    osg::ref_ptr<osgVerse::NodeSelector> selector = new osgVerse::NodeSelector;

    osg::Group* auxiliary = selector->getAuxiliaryRoot();
    osg::StateSet* auxiliarySS = auxiliary ? auxiliary->getStateSet() : NULL;
    check(auxiliary != NULL, "auxiliary root exists");
    check(auxiliarySS != NULL, "auxiliary root owns a state set");

    osg::StateAttribute* attribute = auxiliarySS ?
        auxiliarySS->getAttribute(osg::StateAttribute::DEPTH) : NULL;
    osg::Depth* depth = dynamic_cast<osg::Depth*>(attribute);
    check(depth != NULL, "auxiliary root overrides the depth attribute");
    check(depth && depth->getFunction() == osg::Depth::ALWAYS,
          "depth test always passes, so the bound box is visible through geometry");
    check(depth && !depth->getWriteMask(),
          "depth write is disabled, so post-processing/transparent passes are not disturbed");

    check(auxiliarySS && auxiliarySS->getRenderBinMode() != osg::StateSet::INHERIT_RENDERBIN_DETAILS,
          "auxiliary root uses its own render bin");
    check(auxiliarySS && auxiliarySS->getBinNumber() >= 1000,
          "auxiliary root is drawn after the scene/post-processing bins");

    osg::StateSet* hudSS = selector->getHeadUpDisplayRoot() ?
        selector->getHeadUpDisplayRoot()->getStateSet() : NULL;
    check(hudSS == NULL || hudSS->getAttribute(osg::StateAttribute::DEPTH) == NULL,
          "HUD root keeps the default depth behaviour");

    // The bound and selector geometries must still be valid after the state change
    check(selector->getBoundGeometry() != NULL && selector->getBoundGeometry()->getVertexArray() != NULL,
          "bound geometry is built");
    check(selector->getSelectorGeometry() != NULL && selector->getSelectorGeometry()->getVertexArray() != NULL,
          "selector geometry is built");

    // A selected node must end up in the auxiliary root, which is what carries the state above
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(osg::createTexturedQuadGeometry(
        osg::Vec3(), osg::X_AXIS, osg::Y_AXIS));
    check(selector->addSelectedNode(geode.get()), "a node can be selected");
    check(auxiliary->getNumChildren() > 0, "selection bound is added to the auxiliary root");
    check(selector->getSelectionMap().size() == 1, "selection map holds the node");

    osg::Matrix boundMatrix;
    check(selector->isNodeSelected(geode.get(), boundMatrix), "the node reports as selected");
    selector->removeSelectedNode(geode.get());
    check(selector->getSelectionMap().empty(), "the node can be unselected");

    if (g_failures == 0) std::cout << "All NodeSelector state checks passed.\n";
    else std::cout << g_failures << " check(s) failed.\n";
    return (g_failures == 0) ? 0 : 1;
}
