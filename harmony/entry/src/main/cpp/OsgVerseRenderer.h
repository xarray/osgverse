#ifndef OSGVERSE_HARMONY_RENDERER_H
#define OSGVERSE_HARMONY_RENDERER_H

#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include <osg/ref_ptr>

namespace osgViewer { class Viewer; }
namespace osg { class Group; class GraphicsContext; }

/** Owns the osgViewer and the GraphicsWindowOHOS that renders into the
    XComponent surface. All EGL/OSG work is performed on one render thread,
    started after OnSurfaceCreated delivers the OHNativeWindow. */
class OsgVerseRenderer
{
public:
    static OsgVerseRenderer* instance();

    /** Called from OnSurfaceCreated / OnSurfaceChanged. The first call starts
        the render thread; later calls resize the existing EGL surface. */
    void setSurface(void* window, int width, int height);

    /** Called from OnSurfaceDestroyed. Stops the render loop and drops EGL. */
    void surfaceDestroyed();

    /** Select which demo scene is shown (see demos list in Index.ets). */
    void selectDemo(int index);

    /** Touch input forwarded from DispatchTouchEvent.
        action: 0=down, 1=up, 2=move, 3=cancel. */
    void onTouch(int action, float x, float y);

private:
    OsgVerseRenderer();
    ~OsgVerseRenderer();
    OsgVerseRenderer(const OsgVerseRenderer&);
    OsgVerseRenderer& operator=(const OsgVerseRenderer&);

    void renderLoop();
    osg::ref_ptr<osg::Group> buildScene(int index);

    std::mutex _mutex;
    std::condition_variable _cv;
    std::thread _thread;

    void* _window;          // borrowed OHNativeWindow*
    int _width, _height;
    int _demoIndex;
    int _appliedDemoIndex;
    bool _running;
    bool _surfaceValid;

    // Used only by the render thread
    osg::ref_ptr<osgViewer::Viewer> _viewer;
    osg::ref_ptr<osg::GraphicsContext> _graphicsContext;
};

#endif
