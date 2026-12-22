// Native OpenHarmony graphics window implementation. See GraphicsWindowOHOS.h.
//
// EGL on OHOS exposes the ArkUI XComponent surface as an EGLNativeWindowType,
// which is a struct NativeWindow* (OHNativeWindow*). The handle is created by
// the ArkTS/UIAbility side, not by this library, so this class borrows it.

#ifndef OHOS_PLATFORM
#   define OHOS_PLATFORM 1
#endif

#include "GraphicsWindowOHOS.h"

#include <osg/Notify>
#include <osgGA/EventQueue>
#include <osgGA/GUIEventAdapter>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <native_window/external_window.h>
#include <ace/xcomponent/native_interface_xcomponent.h>

using namespace osg;
using namespace osgVerse;

namespace
{
    const int kTouchDown = 0, kTouchUp = 1, kTouchMove = 2, kTouchCancel = 3;
}

GraphicsWindowOHOS::GraphicsWindowOHOS(osg::GraphicsContext::Traits* traits)
    : osgViewer::GraphicsWindowEmbedded(traits),
      _eglDisplay(NULL), _eglSurface(NULL), _eglContext(NULL), _nativeWindow(NULL),
      _width(0), _height(0), _majorVersion(3), _minorVersion(0), _eglInitialized(false)
{
    WindowData* wd = traits ? static_cast<WindowData*>(traits->inheritedWindowData.get()) : NULL;
    if (wd)
    {
        _nativeWindow = wd->nativeWindow;
        _width = wd->width; _height = wd->height;
        if (wd->majorVersion > 0) _majorVersion = wd->majorVersion;
        _minorVersion = wd->minorVersion;
    }
    if (traits)
    {
        if (_width <= 0) _width = traits->width;
        if (_height <= 0) _height = traits->height;
    }
}

GraphicsWindowOHOS::~GraphicsWindowOHOS()
{
    closeImplementation();
}

bool GraphicsWindowOHOS::initEgl()
{
    if (_nativeWindow == NULL)
    {
        OSG_WARN << "[GraphicsWindowOHOS] No native window supplied. Call "
                    "setNativeWindow() from XComponent OnSurfaceCreated first." << std::endl;
        return false;
    }

    // Query the real surface size from the native window if the caller did not
    // provide one. GET_BUFFER_GEOMETRY reports height then width (per OHOS docs).
    if (_width <= 0 || _height <= 0)
    {
        int32_t h = 0, w = 0;
        if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow*)_nativeWindow,
                                                  GET_BUFFER_GEOMETRY, &h, &w) == 0)
        {
            _width = w; _height = h;
        }
    }
    if (_width <= 0 || _height <= 0)
    {
        OSG_WARN << "[GraphicsWindowOHOS] Could not determine surface size ("
                 << _width << "x" << _height << ")." << std::endl;
        return false;
    }

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY)
    { OSG_WARN << "[GraphicsWindowOHOS] Failed to get EGL display" << std::endl; return false; }

    EGLint major = 0, minor = 0;
    if (!eglInitialize(display, &major, &minor))
    { OSG_WARN << "[GraphicsWindowOHOS] Failed to initialize EGL display" << std::endl; return false; }

    eglBindAPI(EGL_OPENGL_ES_API);

    EGLint configAttribs[] =
    {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_STENCIL_SIZE, 8,
        EGL_SAMPLES, 0,
        EGL_NONE
    };
    EGLConfig config = 0; EGLint numConfigs = 0;
    if (!eglChooseConfig(display, configAttribs, &config, 1, &numConfigs) || numConfigs <= 0)
    {
        OSG_WARN << "[GraphicsWindowOHOS] Failed to choose EGL GLES3 config; "
                    "retrying with minimal attributes" << std::endl;
        EGLint minimalAttribs[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE };
        if (!eglChooseConfig(display, minimalAttribs, &config, 1, &numConfigs) || numConfigs <= 0)
        { OSG_WARN << "[GraphicsWindowOHOS] No GLES3 EGL config available" << std::endl; return false; }
    }

    EGLSurface surface = eglCreateWindowSurface(display, config,
        (EGLNativeWindowType)_nativeWindow, NULL);
    if (surface == EGL_NO_SURFACE)
    {
        OSG_WARN << "[GraphicsWindowOHOS] Failed to create EGL surface: 0x" << std::hex
                 << eglGetError() << std::dec << std::endl;
        return false;
    }

    EGLint contextAttribs[8];
    int n = 0;
    contextAttribs[n++] = EGL_CONTEXT_CLIENT_VERSION; contextAttribs[n++] = _majorVersion;
    if (_minorVersion > 0)
    { contextAttribs[n++] = EGL_CONTEXT_MINOR_VERSION; contextAttribs[n++] = _minorVersion; }
    contextAttribs[n++] = EGL_NONE;
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    if (context == EGL_NO_CONTEXT)
    {
        OSG_WARN << "[GraphicsWindowOHOS] Failed to create EGL GLES" << _majorVersion
                 << " context: 0x" << std::hex << eglGetError() << std::dec << std::endl;
        eglDestroySurface(display, surface);
        return false;
    }

    _eglDisplay = (void*)display;
    _eglSurface = (void*)surface;
    _eglContext = (void*)context;
    _eglInitialized = true;
    OSG_NOTICE << "[GraphicsWindowOHOS] EGL GLES" << _majorVersion << "." << _minorVersion
               << " surface ready: " << _width << "x" << _height << std::endl;
    return true;
}

void GraphicsWindowOHOS::destroyEgl()
{
    if (_eglDisplay != NULL)
    {
        EGLDisplay display = (EGLDisplay)_eglDisplay;
        if (_eglContext != NULL) eglDestroyContext(display, (EGLContext)_eglContext);
        if (_eglSurface != NULL) eglDestroySurface(display, (EGLSurface)_eglSurface);
        eglTerminate(display);
    }
    _eglDisplay = NULL; _eglSurface = NULL; _eglContext = NULL;
    _eglInitialized = false;
}

bool GraphicsWindowOHOS::realizeImplementation()
{
    if (!_eglInitialized && !initEgl()) return false;

    osg::GraphicsContext::Traits* tr = _traits.get();
    int x = tr ? tr->x : 0, y = tr ? tr->y : 0;
    getEventQueue()->syncWindowRectangleWithGraphicsContext();
    getEventQueue()->windowResize(x, y, _width, _height);
    resized(x, y, _width, _height);

    getState()->setUseModelViewAndProjectionUniforms(true);
    getState()->setUseVertexAttributeAliasing(true);
    return true;
}

void GraphicsWindowOHOS::closeImplementation()
{
    destroyEgl();
}

bool GraphicsWindowOHOS::makeCurrentImplementation()
{
    if (!_eglInitialized) return false;
    EGLBoolean ok = eglMakeCurrent((EGLDisplay)_eglDisplay, (EGLSurface)_eglSurface,
                                   (EGLSurface)_eglSurface, (EGLContext)_eglContext);
    if (ok != EGL_TRUE)
        OSG_WARN << "[GraphicsWindowOHOS] eglMakeCurrent failed: 0x" << std::hex
                 << eglGetError() << std::dec << std::endl;
    return ok == EGL_TRUE;
}

bool GraphicsWindowOHOS::releaseContextImplementation()
{
    if (!_eglInitialized) return false;
    return eglMakeCurrent((EGLDisplay)_eglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE,
                          EGL_NO_CONTEXT) == EGL_TRUE;
}

void GraphicsWindowOHOS::swapBuffersImplementation()
{
    if (!_eglInitialized) return;
    eglSwapBuffers((EGLDisplay)_eglDisplay, (EGLSurface)_eglSurface);
}

void GraphicsWindowOHOS::setNativeWindow(void* window, int width, int height)
{
    if (window == _nativeWindow && width == _width && height == _height) return;

    bool wasInitialized = _eglInitialized;
    if (wasInitialized) destroyEgl();
    _nativeWindow = window;
    if (width > 0) _width = width;
    if (height > 0) _height = height;
    if (wasInitialized && _nativeWindow != NULL) initEgl();

    int x = _traits.valid() ? _traits->x : 0, y = _traits.valid() ? _traits->y : 0;
    getEventQueue()->windowResize(x, y, _width, _height);
    resized(x, y, _width, _height);
}

void GraphicsWindowOHOS::surfaceDestroyed()
{
    destroyEgl();
    _nativeWindow = NULL;
}

void GraphicsWindowOHOS::handleTouchEvent(int action, float x, float y, int pointerId)
{
    osgGA::EventQueue* queue = getEventQueue();
    if (!queue) return;

    // OHOS coordinates are in window pixels with Y increasing downwards, which
    // matches OSG's default GUIEventAdapter::Y_INCREASING_DOWNWARDS.
    unsigned int button = (pointerId == 0) ? osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON
                                           : osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON;
    switch (action)
    {
    case kTouchDown:
        queue->mouseButtonPress(x, y, button);
        break;
    case kTouchUp:
        queue->mouseButtonRelease(x, y, button);
        break;
    case kTouchMove:
        queue->mouseMotion(x, y);
        break;
    case kTouchCancel:
        queue->mouseButtonRelease(x, y, button);
        break;
    default:
        break;
    }
}

void GraphicsWindowOHOS::handleMouseEvent(int action, float x, float y, int button)
{
    osgGA::EventQueue* queue = getEventQueue();
    if (!queue) return;

    unsigned int mask = (button & 2) ? osgGA::GUIEventAdapter::MIDDLE_MOUSE_BUTTON :
                        (button & 4) ? osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON
                                     : osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON;
    switch (action)
    {
    case 0: queue->mouseButtonPress(x, y, mask); break;
    case 1: queue->mouseButtonRelease(x, y, mask); break;
    case 2: queue->mouseMotion(x, y); break;
    default: break;
    }
}

void GraphicsWindowOHOS::handleKeyEvent(int action, int code, unsigned int modifiers)
{
    osgGA::EventQueue* queue = getEventQueue();
    if (!queue) return;

    // Map the common OHOS (KeyCode) values to OSG key symbols. Unmapped codes
    // still produce a key event with the raw code so applications can handle
    // them themselves.
    osgGA::GUIEventAdapter::KeySymbol key = (osgGA::GUIEventAdapter::KeySymbol)code;
    switch (code)
    {
    case 0x0D: key = osgGA::GUIEventAdapter::KEY_Return; break;   // KEYCODE_ENTER
    case 0x1B: key = osgGA::GUIEventAdapter::KEY_Escape; break;   // KEYCODE_ESCAPE
    case 0x20: key = osgGA::GUIEventAdapter::KEY_Space; break;    // KEYCODE_SPACE
    case 0x04: key = osgGA::GUIEventAdapter::KEY_BackSpace; break;// KEYCODE_BACK
    case 0x15: key = osgGA::GUIEventAdapter::KEY_Up; break;       // KEYCODE_DPAD_UP
    case 0x16: key = osgGA::GUIEventAdapter::KEY_Down; break;     // KEYCODE_DPAD_DOWN
    case 0x17: key = osgGA::GUIEventAdapter::KEY_Left; break;     // KEYCODE_DPAD_LEFT
    case 0x18: key = osgGA::GUIEventAdapter::KEY_Right; break;    // KEYCODE_DPAD_RIGHT
    default:
        if (code >= '0' && code <= '9') key = (osgGA::GUIEventAdapter::KeySymbol)code;
        else if (code >= 'A' && code <= 'Z') key = (osgGA::GUIEventAdapter::KeySymbol)(code - 'A' + 'a');
        break;
    }

    unsigned int mod = 0;
    if (modifiers & 1) mod |= osgGA::GUIEventAdapter::MODKEY_SHIFT;
    if (modifiers & 2) mod |= osgGA::GUIEventAdapter::MODKEY_CTRL;
    if (modifiers & 4) mod |= osgGA::GUIEventAdapter::MODKEY_ALT;

    osgGA::GUIEventAdapter* event = (action == 0)
        ? queue->keyPress((int)key, queue->getTime())
        : queue->keyRelease((int)key, queue->getTime());
    if (event && mod != 0) event->setModKeyMask(mod);
}

namespace
{
    class OHOSWindowingSystemInterface : public osg::GraphicsContext::WindowingSystemInterface
    {
    public:
        typedef osg::GraphicsContext::ScreenIdentifier ScreenIdentifier;
        typedef osg::GraphicsContext::ScreenSettings ScreenSettings;
        typedef osg::GraphicsContext::ScreenSettingsList ScreenSettingsList;

        OHOSWindowingSystemInterface() { setName("OHOS"); }

        virtual unsigned int getNumScreens(const ScreenIdentifier& = ScreenIdentifier())
        { return 1; }

        virtual void getScreenSettings(const ScreenIdentifier&, ScreenSettings& settings)
        {
            settings.width = 1280; settings.height = 720; settings.refreshRate = 60.0;
        }

        virtual void enumerateScreenSettings(const ScreenIdentifier&,
                                             ScreenSettingsList& settingsList)
        {
            settingsList.clear();
            ScreenSettings settings; getScreenSettings(ScreenIdentifier(), settings);
            settingsList.push_back(settings);
        }

        virtual osg::GraphicsContext* createGraphicsContext(osg::GraphicsContext::Traits* traits)
        {
            return traits ? new GraphicsWindowOHOS(traits) : NULL;
        }
    };
}

extern "C" OSGVERSE_RW_EXPORT void graphicswindow_OHOS(void) {}
static osg::WindowingSystemInterfaceProxy<OHOSWindowingSystemInterface>
    s_proxy_OHOSWindowingSystem("OHOS");
