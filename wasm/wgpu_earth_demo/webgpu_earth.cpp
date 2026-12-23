//
// osgVerse on WebGPU: the Earth + OSGB photogrammetry demo.
//
// Same scene as wasm/earth_demo (NASA GIBS WMTS globe + local ContextCapture
// OSGB tiles), rendered through
//
//     osgViewer -> GraphicsWindowWGPU -> EGL -> gles-on-webgpu -> WebGPU
//
// instead of Emscripten's WebGL 2 emulation. The scene/manipulator setup lives in
// wasm/shared/EarthScene.h so both demos share it.
//

#include <osg/GL>
#include <osg/Notify>
#include <osgViewer/Viewer>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <wrappers/Export.h>

#include "../shared/EarthScene.h"
#include "../shared/WgpuInput.h"
#ifdef WEBGPU_OFFSCREEN
#    include <readerwriter/GraphicsWindowWGPU.h>
#    include "../shared/OffscreenDump.h"
#endif

#include <emscripten.h>
#include <cstdio>

USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
// ContextCapture tile dataset ("metadata.xml.verse_tiles").
USE_OSGPLUGIN(verse_tiles)
// NASA GIBS WMTS globe and its JPEG tiles.
USE_OSGPLUGIN(verse_ogc)
USE_OSGPLUGIN(verse_web)
USE_OSGPLUGIN(jpeg)
// Writes the offscreen verification frames (*.png) to MEMFS.
USE_OSGPLUGIN(png)
// KTX textures embedded in the OSGB tiles ("*.ktx.verse_ktx").
USE_OSGPLUGIN(verse_ktx)
USE_VERSE_WRAPPERS()
// Registers osgVerse::GraphicsWindowWGPU under the "WGPU" windowing system name.
USE_GRAPICSWINDOW_IMPLEMENTATION(WGPU)

namespace
{
constexpr int kWidth = 960;
constexpr int kHeight = 640;
const osg::Vec4 kClearColor(0.025f, 0.04f, 0.075f, 1.0f);

osg::ref_ptr<osgViewer::Viewer> gViewer;
int gFrameCount = 0;

void Tick()
{
    if (!gViewer || gViewer->done())
    {
        emscripten_cancel_main_loop();
        return;
    }

    ++gFrameCount;
    gViewer->frame();

    if (gFrameCount == 1) std::printf("[wgpu_earth_demo] first frame submitted\n");
#ifdef WEBGPU_OFFSCREEN
    if (gFrameCount == 60 || gFrameCount == 120)
    {
        char name[32];
        std::snprintf(name, sizeof(name), "earth_%d.png", gFrameCount);
        wasm_demo::dumpFrame("wgpu_earth_demo", name, kWidth, kHeight, kClearColor,
                             gFrameCount == 120);
    }
    if (gFrameCount >= 120) emscripten_cancel_main_loop();
#endif
}

}  // namespace

#define SERVER_ADDR "http://127.0.0.1:8000/assets"

int main(int argc, char** argv)
{
    // Fixed-function removal is part of the default GLES parameters.
    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osg::setNotifyLevel(osg::NOTICE);
    osgVerse::updateOsgBinaryWrappers();

    osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
    wasm_demo::EarthScene scene =
        wasm_demo::setupEarthScene(viewer.get(), SERVER_ADDR, "EarthWASM");
    if (!scene.ok) return 1;

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = kWidth; traits->height = kHeight;
    traits->alpha = 8; traits->depth = 24; traits->stencil = 8;
    traits->windowDecoration = false; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "WGPU";

#ifdef WEBGPU_OFFSCREEN
    osg::ref_ptr<osgVerse::GraphicsWindowWGPU> window =
        new osgVerse::GraphicsWindowWGPU(traits.get());
    window->setOffscreen(true);
    osg::ref_ptr<osg::GraphicsContext> gc = window;
#else
    osg::ref_ptr<osg::GraphicsContext> gc =
        osg::GraphicsContext::createGraphicsContext(traits.get());
#endif
    if (!gc.valid())
    {
        std::printf("[wgpu_earth_demo] could not create the WGPU graphics context\n");
        wasm_demo::reportSceneStatus("EarthWASM", "Unable to create the WebGPU graphics context", false);
        return 1;
    }

    osg::Camera* camera = viewer->getCamera();
    camera->setGraphicsContext(gc.get());
    camera->setViewport(0, 0, traits->width, traits->height);
    camera->setDrawBuffer(GL_BACK);
    camera->setReadBuffer(GL_BACK);
    viewer->home();
    viewer->realize();
    gViewer = viewer;

#ifndef WEBGPU_OFFSCREEN
    // The canvas texture taken while EGL was initialized belongs to this task;
    // submit whatever realize() recorded before the first animation frame.
    glFlush();
    wasm_demo::installWgpuInput(viewer.get(), kWidth, kHeight);
#endif

    emscripten_set_main_loop(Tick, 0, 0);
    return 0;
}
