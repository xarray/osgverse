#include <SDL.h>
#include <osg/io_utils>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <wrappers/Export.h>
#include "../shared/GaussianScene.h"

USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)

osg::ref_ptr<osgViewer::Viewer> g_viewer;
void loop() { g_viewer->frame(); }

int main(int argc, char** argv)
{
    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::updateOsgBinaryWrappers();

    osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
    if (!wasm_demo::setupGaussianScene(viewer.get(), "GaussianWASM")) return 1;

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = 960; traits->height = 640;
    traits->alpha = 0; traits->depth = 24; traits->stencil = 0;
    traits->windowDecoration = true; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "SDL";

    osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits.get());
    if (!gc.valid())
    {
        wasm_demo::reportSceneStatus("GaussianWASM", "Unable to create the WebGL graphics context", false);
        return 1;
    }

    viewer->getCamera()->setGraphicsContext(gc.get());
    viewer->getCamera()->setViewport(0, 0, traits->width, traits->height);
    viewer->getCamera()->setDrawBuffer(GL_BACK);
    viewer->getCamera()->setReadBuffer(GL_BACK);
    viewer->home();
    g_viewer = viewer;

    atexit(SDL_Quit);
    emscripten_set_main_loop(loop, -1, 0);
    return 0;
}
