// GraphicsWindowOHOS - an OpenGL ES 3 window backed by an OpenHarmony
// OHNativeWindow. Unlike GraphicsWindowSDL/GLFW this class does not create the
// platform window itself: on OHOS the ArkUI XComponent owns the surface and
// hands its OHNativeWindow to native code in OH_NativeXComponent_Callback::
// OnSurfaceCreated(window). The application forwards that handle (and later
// size changes / input events) to this class.
//
// Usage from an embedded OHOS application:
//   auto traits = osg::GraphicsContext::Traits::create();
//   traits->windowingSystemPreference = "OHOS";
//   osgVerse::GraphicsWindowOHOS::WindowData* wd =
//       new osgVerse::GraphicsWindowOHOS::WindowData;
//   wd->nativeWindow = window;  // void* from OnSurfaceCreated
//   wd->width = w; wd->height = h;
//   traits->inheritedWindowData = wd;
//   traits->windowDecoration = false;
//   osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits);
//   // In XComponent callbacks:
//   windowOHOS->setNativeWindow(window, w, h);   // OnSurfaceCreated/Changed
//   windowOHOS->handleTouchEvent(...);           // DispatchTouchEvent
//   windowOHOS->handleMouseEvent(...);           // DispatchMouseEvent
//   windowOHOS->handleKeyEvent(...);             // key event
//   windowOHOS->surfaceDestroyed();              // OnSurfaceDestroyed
//
// Register the windowing system first with USE_GRAPICSWINDOW_IMPLEMENTATION(OHOS)
// (or call osgVerse::registerOHOSWindowingSystem() directly).

#ifndef OSGVERSE_GRAPHICSWINDOWOHOS_H
#define OSGVERSE_GRAPHICSWINDOWOHOS_H

#include <osg/Version>
#include <osgViewer/GraphicsWindow>
#include "Export.h"

namespace osgVerse
{
    class OSGVERSE_RW_EXPORT GraphicsWindowOHOS : public osgViewer::GraphicsWindowEmbedded
    {
    public:
        /** Data passed through Traits::inheritedWindowData to hand the native
            window to the graphics context. */
        struct OSGVERSE_RW_EXPORT WindowData : public osg::Referenced
        {
            WindowData()
                : nativeWindow(NULL), majorVersion(3), minorVersion(0), width(0), height(0) {}
            void* nativeWindow;   // OHNativeWindow* from XComponent OnSurfaceCreated
            int majorVersion, minorVersion;  // Requested GLES version (default 3.0)
            int width, height;               // Initial surface size (queried if 0)
        };

        GraphicsWindowOHOS(osg::GraphicsContext::Traits* traits);
        virtual const char* libraryName() const { return "osgVerse"; }
        virtual const char* className() const { return "GraphicsWindowOHOS"; }
        virtual bool isSameKindAs(const osg::Object* object) const
        { return dynamic_cast<const GraphicsWindowOHOS*>(object) != 0; }

        virtual bool valid() const { return _eglInitialized; }
        virtual bool isRealizedImplementation() const { return _eglInitialized; }

        virtual bool realizeImplementation();
        virtual void closeImplementation();
        virtual bool makeCurrentImplementation();
        virtual bool releaseContextImplementation();
        virtual void swapBuffersImplementation();

        /** Called by the app's XComponent OnSurfaceCreated/OnSurfaceChanged
            callback. Recreates the EGL window surface when the handle changes. */
        void setNativeWindow(void* window, int width, int height);

        /** Called by the app's XComponent OnSurfaceDestroyed callback. */
        void surfaceDestroyed();

        /** Feed touch input. action: 0=down, 1=up, 2=move, 3=cancel. */
        void handleTouchEvent(int action, float x, float y, int pointerId = 0);

        /** Feed mouse input. action: 0=down, 1=up, 2=move; button: 1=left,2=middle,4=right. */
        void handleMouseEvent(int action, float x, float y, int button = 1);

        /** Feed key input. action: 0=down, 1=up. code is an OHOS key code. */
        void handleKeyEvent(int action, int code, unsigned int modifiers = 0);

        int getSurfaceWidth() const { return _width; }
        int getSurfaceHeight() const { return _height; }
        bool isEglReady() const { return _eglDisplay != NULL && _eglContext != NULL; }

    protected:
        virtual ~GraphicsWindowOHOS();

        bool initEgl();
        void destroyEgl();

        void* _eglDisplay;
        void* _eglSurface;
        void* _eglContext;
        void* _nativeWindow;   // OHNativeWindow* (borrowed, owned by XComponent)
        int _width, _height;
        int _majorVersion, _minorVersion;
        bool _eglInitialized;
    };
}

/** Referenced by USE_GRAPICSWINDOW_IMPLEMENTATION(OHOS). */
extern "C" OSGVERSE_RW_EXPORT void graphicswindow_OHOS(void);

#endif
