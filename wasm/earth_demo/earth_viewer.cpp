#include <SDL.h>
#include <readerwriter/Utilities.h>
#include "earth_viewer.h"
#include "../shared/EarthScene.h"

#include <wrappers/Export.h>
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_OSGPLUGIN(verse_ogc)
USE_VERSE_WRAPPERS()
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)

osg::ref_ptr<Application> g_app = new Application;
void loop() { g_app->frame(); }

#define SERVER_ADDR "http://127.0.0.1:8000/assets"

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osg::setNotifyLevel(osg::NOTICE);
    osgVerse::updateOsgBinaryWrappers();

    osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
    wasm_demo::EarthScene scene =
        wasm_demo::setupEarthScene(viewer.get(), SERVER_ADDR, "EarthWASM");
    if (!scene.ok) return 1;

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = 960; traits->height = 640;
    traits->alpha = 0; traits->depth = 24; traits->stencil = 0;
    traits->windowDecoration = true; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "SDL";

    osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits.get());
    if (!gc.valid())
    {
        wasm_demo::reportSceneStatus("EarthWASM", "Unable to create the WebGL graphics context", false);
        return 1;
    }

    viewer->getCamera()->setGraphicsContext(gc.get());
    viewer->getCamera()->setViewport(0, 0, traits->width, traits->height);
    viewer->getCamera()->setDrawBuffer(GL_BACK);
    viewer->getCamera()->setReadBuffer(GL_BACK);
    viewer->home();

    atexit(SDL_Quit);
    g_app->setViewer(viewer.get());
    emscripten_set_fullscreenchange_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, Application::fullScreenCallback);
    emscripten_set_webglcontextlost_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, &Application::contextLostCallback);
    emscripten_set_webglcontextrestored_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, &Application::contextRestoredCallback);
    emscripten_set_resize_callback(
        EMSCRIPTEN_EVENT_TARGET_WINDOW, g_app.get(), 1, &Application::canvasWindowResized);
    emscripten_set_main_loop(loop, -1, 0);
    return 0;
}
