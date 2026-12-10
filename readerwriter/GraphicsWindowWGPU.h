//
// osgVerse::GraphicsWindowWGPU - an OpenGL ES 3 context on the page's canvas,
// with every gl*() call implemented by gles-on-webgpu on top of WebGPU.
//
// It is the WebGPU counterpart of GraphicsWindowSDL: the same "create an EGL
// display, pick a config, make a window surface and a context" sequence, except
// that
//   * eglGetPlatformDisplayEXT() is asked for EGL_PLATFORM_ANGLE_TYPE_WEBGPU_ANGLE,
//   * the native window is the CSS selector of the page's canvas (on Emscripten
//     EGLNativeWindowType is an int, so the string travels as a pointer), and
//   * the frame is submitted by eglSwapBuffers(), because the WebGPU back-end
//     queues everything into a command encoder that only reaches the GPU there.
//
// Register it once with USE_GRAPICSWINDOW_IMPLEMENTATION(WGPU) and select it
// with traits->windowingSystemPreference = "WGPU".
//

#ifndef OSGVERSE_GRAPHICSWINDOWWGPU_H
#define OSGVERSE_GRAPHICSWINDOWWGPU_H

#include <osgViewer/GraphicsWindow>

namespace osgVerse
{
    class GraphicsWindowWGPU : public osgViewer::GraphicsWindowEmbedded
    {
    public:
        GraphicsWindowWGPU(osg::GraphicsContext::Traits* traits);

        /** EGL is created here rather than in the constructor so the caller can
            still decide not to use the window. */
        virtual bool realizeImplementation();
        virtual bool makeCurrentImplementation();
        virtual bool releaseContextImplementation();
        virtual void swapBuffersImplementation();
        virtual void closeImplementation();

        /** osgViewer::GraphicsWindowEmbedded reports itself as realized from the
            moment it is constructed, because it has no surface of its own. This
            window has one, so realization has to follow EGL: otherwise
            osgViewer::Viewer::isRealized() is already true before
            Viewer::realize(), and StandardPipelineViewer::realize() returns
            early without creating the pipeline. */
        virtual bool isRealizedImplementation() const { return _eglInitialized; }

        bool isEglReady() const { return _eglDisplay != NULL && _eglContext != NULL; }

        /** Offscreen mode: create an EGL pbuffer instead of a window surface on
            the page's canvas. WebGPU can render into a pbuffer without a swap
            chain, which is the only way to run this back-end in headless Chrome
            (the browser cannot create a WebGPU canvas swap chain there). Set it
            before realize(); the frame is then submitted by glFlush(). */
        void setOffscreen(bool offscreen) { _offscreen = offscreen; }
        bool isOffscreen() const { return _offscreen; }

    protected:
        virtual ~GraphicsWindowWGPU();

        bool initEgl(int& outWidth, int& outHeight);

        void* _eglDisplay;
        void* _eglSurface;
        void* _eglContext;
        bool _eglInitialized;
        bool _offscreen;
    };

    /** Register the "WGPU" windowing system with osg::GraphicsContext.
        USE_GRAPICSWINDOW_IMPLEMENTATION(WGPU) does this automatically. */
    extern void registerWGPUWindowingSystem();
}

#endif
