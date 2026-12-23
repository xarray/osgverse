//
// osgVerse on WebGPU: the 3D Gaussian Splatting demo.
//
// Same scene as wasm/gaussian_demo (preloaded assets/models/3dgs_parrot.splat
// rendered with the TEX2D instancing path), rendered through
//
//     osgViewer -> GraphicsWindowWGPU -> EGL -> gles-on-webgpu -> WebGPU
//
// instead of Emscripten's WebGL 2 emulation. The scene/sorter setup lives in
// wasm/shared/GaussianScene.h so both demos share it.
//

#include <osg/GL>
#include <osg/Notify>
#include <osgViewer/Viewer>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <wrappers/Export.h>

#include "../shared/GaussianScene.h"
#include "../shared/WgpuInput.h"
#ifdef WEBGPU_OFFSCREEN
#    include <readerwriter/GraphicsWindowWGPU.h>
#    include "../shared/OffscreenDump.h"
#endif

#include <emscripten.h>
#include <cstdio>

USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
// Reads the preloaded .splat model through verse_3dgs.
USE_OSGPLUGIN(verse_3dgs)
// Writes the offscreen verification frames (*.png) to MEMFS.
USE_OSGPLUGIN(png)
USE_VERSE_WRAPPERS()
// Registers osgVerse::GraphicsWindowWGPU under the "WGPU" windowing system name.
USE_GRAPICSWINDOW_IMPLEMENTATION(WGPU)

namespace
{
constexpr int kWidth = 960;
constexpr int kHeight = 640;
const osg::Vec4 kClearColor(0.055f, 0.065f, 0.09f, 1.0f);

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

    if (gFrameCount == 1) std::printf("[wgpu_gaussian_demo] first frame submitted\n");
#ifdef WEBGPU_OFFSCREEN
    if (gFrameCount == 20 || gFrameCount == 60)
    {
        char name[32];
        std::snprintf(name, sizeof(name), "gaussian_%d.png", gFrameCount);
        wasm_demo::dumpFrame("wgpu_gaussian_demo", name, kWidth, kHeight, kClearColor,
                             gFrameCount == 60);
    }
    if (gFrameCount >= 60) emscripten_cancel_main_loop();
#endif
}

}  // namespace

int main(int argc, char** argv)
{
    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::updateOsgBinaryWrappers();

    osg::ref_ptr<osgViewer::Viewer> viewer = new osgViewer::Viewer;
    if (!wasm_demo::setupGaussianScene(viewer.get(), "GaussianWASM")) return 1;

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
        std::printf("[wgpu_gaussian_demo] could not create the WGPU graphics context\n");
        wasm_demo::reportSceneStatus("GaussianWASM", "Unable to create the WebGPU graphics context", false);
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
