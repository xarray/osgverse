// ============================================================================ runtime window mode
//
// Wave 14 (perf4): fullscreen / resolution presets that switch INSTANTLY, without rebuilding a
// single render target or restarting the process.
//
// Why this is cheap: the interactive mode renders its internal output at the desktop size
// (2560x1440 on the reference machine, 16:9) and the scene at output * renderScale (0.8 by default
// -> 2048x1152). Every FBO in the post chain is sized from that internal output; the ONLY thing
// that follows the window is the present camera's viewport, which blits the finished image onto
// the default framebuffer. So:
//   - windowed 1600x900   -> present viewport 1600x900 (downscale of the 2560x1440 output),
//   - fullscreen 2560x1440 -> present viewport 2560x1440 (1:1),
//   - windowed 2400x1350  -> present viewport 2400x1350,
// all with the same FBOs, the same shaders and the same 16:9 framing (no letterbox, no stretch).
// Only the Win32 window rectangle changes: a borderless WS_POPUP window is simply moved/resized to
// the monitor rect (fullscreen) or to a centred client rect (windowed).
//
// --shot / --bake-assets do NOT use any of this: those runs build their targets at the requested
// -Res/TW_RES size exactly as before, so the 2560x1267 reference compare and the 960 hash are
// byte-identical to the previous build. In a shot the window stays the requested size.
//
// This file is included twice from tidewater_main.cpp:
//   1. before tunables.inc (declarations only, so panel.inc can call twWindow::*),
//   2. right before main() with TW_WINDOW_IMPL defined (the implementation).
//
// API is deliberately plain C++ (no OSG window types in the signatures) so the settings panel and
// the shell can call it without knowing about OSG.
#ifndef TW_WINDOW_API
#define TW_WINDOW_API
#include <osg/Vec2i>
namespace twWindow
{
    // The window system is realised and the HWND is known.
    bool ready();
    // True while the game window covers the monitor rect.
    bool isFullscreen();
    // Fullscreen switching is supported on this platform/build (Win32 borderless).
    bool isFullscreenSupported();
    // Vertical sync state / toggle. setVSync() applies wglSwapIntervalEXT on the current context
    // and returns whether it took effect. The default is OFF (same as the previous build unless
    // TW_VSYNC=1); the panel row drives this at runtime.
    bool isVSync();
    bool hasVSync();
    bool setVSync(bool on);
    // Enter/leave fullscreen immediately. Leaving returns to the last windowed preset size.
    void setFullscreen(bool on);
    void toggleFullscreen();
    // Windowed client-size preset (e.g. 1600x900). While fullscreen this first leaves fullscreen.
    // Sizes are clamped to the monitor; the internal output size never changes.
    void setResolution(int w, int h);
    // Current client size in pixels (the present viewport size).
    osg::Vec2i currentWindowSize();
    void currentWindowSize(int& w, int& h);
    // Internal output size: desktop in interactive mode, requested size in --shot mode.
    osg::Vec2i currentOutputSize();
    void currentOutputSize(int& w, int& h);
    // Primary monitor rectangle (2560x1440 here).
    osg::Vec2i desktopSize();
    void desktopSize(int& w, int& h);
}
#endif // TW_WINDOW_API

#ifdef TW_WINDOW_IMPL
// ---------------------------------------------------------------------------- implementation
#if defined(_WIN32) && !defined(VERSE_NO_NATIVE_WINDOW)
namespace twWindow
{
namespace
{
    HWND s_hwnd = 0;
    osgViewer::GraphicsWindowWin32* s_gw = 0;
    bool s_ready = false;
    bool s_fullscreen = false;
    bool s_vsync = false;
    int s_deskX = 0, s_deskY = 0, s_deskW = 0, s_deskH = 0;   // monitor rect (physical pixels)
    int s_winW = 1600, s_winH = 900;                          // last windowed client preset

    void readMonitor()
    {
        s_deskX = 0; s_deskY = 0; s_deskW = 1920; s_deskH = 1080;
        if (!s_hwnd) return;
        HMONITOR mon = ::MonitorFromWindow(s_hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (mon && ::GetMonitorInfoA(mon, &mi))
        {
            s_deskX = mi.rcMonitor.left;
            s_deskY = mi.rcMonitor.top;
            s_deskW = mi.rcMonitor.right - mi.rcMonitor.left;
            s_deskH = mi.rcMonitor.bottom - mi.rcMonitor.top;
        }
        if (s_deskW < 320) s_deskW = 1920;
        if (s_deskH < 200) s_deskH = 1080;
    }

    void readClient(int& w, int& h)
    {
        w = s_winW; h = s_winH;
        if (!s_hwnd) return;
        RECT cr;
        if (::GetClientRect(s_hwnd, &cr))
        {
            const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
            if (cw > 0 && ch > 0) { w = cw; h = ch; }
        }
    }

    // The window is borderless (traits->windowDecoration == false), so the client rect IS the
    // window rect and SetWindowPos takes the client size directly. Use OSG's own
    // GraphicsWindow::setWindowRectangle so the OSG-side resize bookkeeping / WM_SIZE event runs
    // exactly as it would for a user resize.
    void placeWindow(int x, int y, int w, int h)
    {
        if (w < 320) w = 320;
        if (h < 200) h = 200;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (s_gw)
        {
            s_gw->setWindowRectangle(x, y, w, h);
        }
        else if (s_hwnd)
        {
            ::SetWindowPos(s_hwnd, HWND_TOP, x, y, w, h, SWP_SHOWWINDOW | SWP_FRAMECHANGED);
        }
        if (s_hwnd)
        {
            ::SetForegroundWindow(s_hwnd);
            ::BringWindowToTop(s_hwnd);
        }
    }

    void notifyResized()
    {
        // The player accumulates raw client-relative mouse deltas; the first move after a window
        // rect change can carry a jump. Drop the previous sample so the camera does not twitch.
        twPlayer::g_in.haveLast = false;
    }

    void applyWindowed()
    {
        int w = s_winW, h = s_winH;
        if (w > s_deskW) w = s_deskW;
        if (h > s_deskH) h = s_deskH;
        if (w < 320) w = 320;
        if (h < 200) h = 200;
        const int x = s_deskX + std::max(0, (s_deskW - w) / 2);
        const int y = s_deskY + std::max(0, (s_deskH - h) / 2);
        placeWindow(x, y, w, h);
        OSG_NOTICE << "[Tidewater] window: windowed " << w << "x" << h << " at " << x << "," << y
                   << " (client " << w << "x" << h << ", internal output unchanged)"
                   << std::endl;
        notifyResized();
    }

    void applyFullscreen()
    {
        // Cover the whole monitor, including the taskbar: a brief HWND_TOPMOST then back to
        // HWND_NOTOPMOST raises the borderless window above the shell without leaving it always
        // on top (the panel is a child window and the overlay is owned, so both stay above it).
        if (s_gw) s_gw->setWindowRectangle(s_deskX, s_deskY, s_deskW, s_deskH);
        if (s_hwnd)
        {
            ::SetWindowPos(s_hwnd, HWND_TOPMOST, s_deskX, s_deskY, s_deskW, s_deskH,
                           SWP_SHOWWINDOW | SWP_FRAMECHANGED);
            ::SetWindowPos(s_hwnd, HWND_NOTOPMOST, s_deskX, s_deskY, s_deskW, s_deskH,
                           SWP_SHOWWINDOW | SWP_FRAMECHANGED);
            ::SetForegroundWindow(s_hwnd);
            ::BringWindowToTop(s_hwnd);
        }
        OSG_NOTICE << "[Tidewater] window: fullscreen " << s_deskW << "x" << s_deskH
                   << " (monitor " << s_deskX << "," << s_deskY << "), internal output unchanged"
                   << std::endl;
        notifyResized();
    }

    const char* modeName() { return s_fullscreen ? "fullscreen" : "windowed"; }
}

bool ready() { return s_ready; }
bool isFullscreen() { return s_fullscreen; }
bool isFullscreenSupported() { return true; }
bool isVSync() { return s_vsync; }
bool hasVSync() { return s_gw != 0; }

bool setVSync(bool on)
{
    if (!s_gw) return false;
    // OSG only calls wglSwapIntervalEXT from setSyncToVBlank, and wglSwapIntervalEXT applies to
    // the CURRENT context: make it current or the call silently does nothing.
    s_gw->makeCurrent();
    s_gw->setSyncToVBlank(on);
    s_gw->releaseContext();
    s_vsync = on;
    OSG_NOTICE << "[Tidewater] window: vsync " << (on ? "on" : "off") << std::endl;
    return true;
}

void setResolution(int w, int h)
{
    if (!s_ready) return;
    if (w < 320) w = 320;
    if (h < 200) h = 200;
    if (w > s_deskW) w = s_deskW;
    if (h > s_deskH) h = s_deskH;
    s_winW = w; s_winH = h;
    const bool wasFull = s_fullscreen;
    s_fullscreen = false;
    applyWindowed();
    OSG_NOTICE << "[Tidewater] window: resolution preset " << w << "x" << h
               << (wasFull ? " (left fullscreen)" : "") << std::endl;
}

void setFullscreen(bool on)
{
    if (!s_ready) return;
    if (on == s_fullscreen) return;
    if (on)
    {
        int cw = 0, ch = 0;
        readClient(cw, ch);
        if (cw >= 320 && ch >= 200)
        {
            // Remember what the user was looking at so leaving fullscreen returns to it.
            if (cw != s_deskW || ch != s_deskH)
            {
                s_winW = cw; s_winH = ch;
            }
        }
        s_fullscreen = true;
        applyFullscreen();
    }
    else
    {
        s_fullscreen = false;
        applyWindowed();
    }
}

void toggleFullscreen()
{
    if (!s_ready) return;
    OSG_NOTICE << "[Tidewater] window: toggle fullscreen (" << modeName() << " -> "
               << (s_fullscreen ? "windowed" : "fullscreen") << ")" << std::endl;
    setFullscreen(!s_fullscreen);
}

osg::Vec2i currentWindowSize()
{
    int w = 0, h = 0;
    readClient(w, h);
    return osg::Vec2i(w, h);
}
void currentWindowSize(int& w, int& h) { readClient(w, h); }

osg::Vec2i currentOutputSize()
{
    if (g_outW > 0 && g_outH > 0) return osg::Vec2i(g_outW, g_outH);
    return osg::Vec2i(s_deskW, s_deskH);
}
void currentOutputSize(int& w, int& h)
{
    if (g_outW > 0 && g_outH > 0) { w = g_outW; h = g_outH; }
    else { w = s_deskW; h = s_deskH; }
}

osg::Vec2i desktopSize() { return osg::Vec2i(s_deskW, s_deskH); }
void desktopSize(int& w, int& h) { w = s_deskW; h = s_deskH; }

// Called once after viewer.realize() (the HWND exists). winW/winH is the windowed client size the
// window was created with; vsyncOn is the initial TW_VSYNC state the main() block applied.
bool init(osgViewer::GraphicsWindow* gw, int winW, int winH, bool vsyncOn)
{
    s_hwnd = 0; s_gw = 0; s_ready = false; s_fullscreen = false;
    if (!gw) return false;
    s_gw = dynamic_cast<osgViewer::GraphicsWindowWin32*>(gw);
    if (!s_gw) return false;
    s_hwnd = s_gw->getHWND();
    if (!s_hwnd) { s_gw = 0; return false; }
    readMonitor();
    s_winW = (winW > 0) ? winW : 1600;
    s_winH = (winH > 0) ? winH : 900;
    s_vsync = vsyncOn;
    s_ready = true;
    OSG_NOTICE << "[Tidewater] window: ready hwnd=" << (void*)s_hwnd << " monitor "
               << s_deskX << "," << s_deskY << " " << s_deskW << "x" << s_deskH
               << " windowed=" << s_winW << "x" << s_winH << " vsync=" << (s_vsync ? "on" : "off")
               << std::endl;
    return true;
}
} // namespace twWindow
#else
// Non-Win32: every entry point degrades to a no-op so the panel still links.
namespace twWindow
{
bool init(osgViewer::GraphicsWindow*, int, int, bool) { return false; }
bool ready() { return false; }
bool isFullscreen() { return false; }
bool isFullscreenSupported() { return false; }
bool isVSync() { return false; }
bool hasVSync() { return false; }
bool setVSync(bool) { return false; }
void setFullscreen(bool) {}
void toggleFullscreen() {}
void setResolution(int, int) {}
osg::Vec2i currentWindowSize() { return osg::Vec2i(0, 0); }
void currentWindowSize(int& w, int& h) { w = 0; h = 0; }
osg::Vec2i currentOutputSize() { return osg::Vec2i(0, 0); }
void currentOutputSize(int& w, int& h) { w = 0; h = 0; }
osg::Vec2i desktopSize() { return osg::Vec2i(0, 0); }
void desktopSize(int& w, int& h) { w = 0; h = 0; }
}
#endif
#endif // TW_WINDOW_IMPL
