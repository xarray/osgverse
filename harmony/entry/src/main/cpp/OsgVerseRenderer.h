#ifndef OSGVERSE_HARMONY_RENDERER_H
#define OSGVERSE_HARMONY_RENDERER_H

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include <osg/ref_ptr>

namespace osgViewer { class Viewer; }
namespace osg { class GraphicsContext; }

/** Owns the osgViewer(s) and the GraphicsWindowOHOS that renders them into the
    XComponent surface. All EGL/OSG work is performed on one render thread,
    started after OnSurfaceCreated delivers the OHNativeWindow.

    Mirrors the three Android demos, sharing their setup code from wasm/shared:
      0 - PBR + Deferred  (Sponza with Standard Deferred pipeline and IBL)
      1 - Earth + OSGB    (NASA GIBS WMTS globe and local ContextCapture tiles)
      2 - Gaussian Splatting (3dgs_parrot.splat with TEX2D instancing)
    Resources are read from filesDir/assets, extracted from the HAP rawfile by
    AssetExtractor before rendering starts. */
class OsgVerseRenderer
{
public:
    static OsgVerseRenderer* instance();

    /** Absolute path of the extracted assets directory (filesDir/assets).
        Must be set before the render loop builds the scene. */
    void setAssetDir(const std::string& dir);

    /** Select the active demo (0=PBR, 1=Earth, 2=Gaussian). Safe to call from
        the ArkTS/NAPI thread at any time; applied by the render thread. */
    void selectDemo(int index);

    /** Called from OnSurfaceCreated / OnSurfaceChanged. The first call starts
        the render thread; later calls resize the existing EGL surface. */
    void setSurface(void* window, int width, int height);

    /** Called from OnSurfaceDestroyed. Stops the render loop and drops EGL. */
    void surfaceDestroyed();

    /** Touch input forwarded from DispatchTouchEvent.
        action: 0=down, 1=up, 2=move, 3=cancel. */
    void onTouch(int action, float x, float y);

private:
    OsgVerseRenderer();
    ~OsgVerseRenderer();
    OsgVerseRenderer(const OsgVerseRenderer&);
    OsgVerseRenderer& operator=(const OsgVerseRenderer&);

    void renderLoop();

    std::mutex _mutex;
    std::condition_variable _cv;
    std::thread _thread;

    std::string _assetDir;          // filesDir/assets (set from ArkTS)
    void* _window;                  // borrowed OHNativeWindow*
    int _width, _height;
    int _demoIndex;                 // requested demo (set from ArkTS)
    bool _running;
    bool _surfaceValid;

    // Used only by the render thread
    osg::ref_ptr<osgViewer::Viewer> _viewer;
    osg::ref_ptr<osg::GraphicsContext> _graphicsContext;
    int _appliedDemoIndex;
};

#endif
