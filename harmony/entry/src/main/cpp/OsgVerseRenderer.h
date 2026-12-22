#ifndef OSGVERSE_HARMONY_RENDERER_H
#define OSGVERSE_HARMONY_RENDERER_H

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include <osg/ref_ptr>

namespace osgViewer { class Viewer; }
namespace osg { class Group; class GraphicsContext; }
namespace osgVerse { class Pipeline; }

/** Owns the osgViewer and the GraphicsWindowOHOS that renders the PBR scene
    into the XComponent surface. All EGL/OSG work is performed on one render
    thread, started after OnSurfaceCreated delivers the OHNativeWindow.

    The renderer runs osgVerse's Standard Deferred pipeline over the Sponza
    model with IBL lighting from the sunset skybox, mirroring the Android and
    wasm/pbr_demo examples. Resources are read from filesDir/assets, extracted
    from the HAP rawfile by AssetExtractor before rendering starts. */
class OsgVerseRenderer
{
public:
    static OsgVerseRenderer* instance();

    /** Absolute path of the extracted assets directory (filesDir/assets).
        Must be set before the render loop builds the scene. */
    void setAssetDir(const std::string& dir);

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
    bool _running;
    bool _surfaceValid;

    // Used only by the render thread
    osg::ref_ptr<osgViewer::Viewer> _viewer;
    osg::ref_ptr<osg::GraphicsContext> _graphicsContext;
};

#endif
