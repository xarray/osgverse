// M2 N7: the application shell -- keyart start screen, HUD, F1 controls sheet, photo mode and
// the pre-realise "Building world" splash.
//
// The reference project draws all of this in DOM/CSS (src/ui/UI.js: _buildHUD 1920-1980,
// _buildHelp 2122-2183, _buildStart 2185-2203, photo mode 3100-3160, loader 3213-3340 and
// ui.css tw-start / tw-help / tw-glass / tw-stats / loader-*). This port has no browser, no Qt
// and no ImGui, so the shell is a second GDI+ layered window exactly like the settings panel
// (panel.inc), with one difference: it is per-pixel alpha (UpdateLayeredWindow) instead of a
// global-alpha card, so the HUD floats over the sea without a dark rectangle around it.
//
// Invariants this file must keep:
//   * The overlay is an OWNED top-level popup of the game window (WS_EX_LAYERED | WS_EX_NOACTIVATE
//     | WS_EX_TOOLWINDOW), repositioned onto the game's client rect every frame. It never takes
//     focus, so the game window keeps receiving WASD/mouse; when only the HUD / photo hint is up
//     the window is also WS_EX_TRANSPARENT (click-through). Start and the controls sheet are the
//     only states that accept mouse input (click to start / close).
//   * --shot (and TW_SEQ) runs must be untouched: the overlay is NOT created unless the shell is
//     explicitly allowed into a shot run (TW_SHELL_SHOT=1 or TW_START/TW_F1/TW_PHOTO/TW_HUD=1).
//     `TW_SHELL=0` disables the shell and the splash entirely.
//   * Keyboard: handled through TimeScaleHandler (the same real key path as H/T/M): P photo,
//     F1/? controls, Esc closes help/photo, Enter/Space starts. H is left to TimeScaleHandler
//     but blocked here while the start screen or photo mode is up.
//   * Text is GDI+; all Chinese strings use Microsoft YaHei UI (Segoe UI has no CJK glyphs, see
//     panel.inc's font comment). Start/help copy follows the reference's English strings; the
//     port's Chinese chrome is used for the HUD key hints / footer, as in panel.inc.
//
// Included from tidewater_main.cpp after audio.inc / player.inc / boat.inc (it reads their
// public state), before main().
#ifndef TW_SHELL_INC
#define TW_SHELL_INC

#ifdef _WIN32

#include <windows.h>
#include <windowsx.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------- audio tab glue
// The audio tab lives in tunables.inc, which is included before audio.inc; it therefore reaches
// the live mixer through these small definitions (declared in tunables.inc, defined here after
// audio.inc). The two-way sync is what keeps the panel rows and the M key honest:
//   panel slider/toggle -> g_v.masterVolume / g_v.muted -> tw_audio::setMasterVolume/setMuted
//   M key -> tw_audio::toggleMute -> g_v.* (so the rows follow the key)
namespace tw_tune
{
static float g_audioUiMaster = -1.0f;
static bool g_audioUiMuted = false;
static bool g_audioUiSeeded = false;

static const char* infoAudioMaster()
{
    static char b[16];
    std::snprintf(b, sizeof(b), "%d%%", (int)(tw_audio::masterVolume() * 100.0f + 0.5f));
    return b;
}

static const char* infoAudioMuted()
{
    return tw_audio::isMuted() ? "已静音" : "未静音";
}

static void syncAudioUi()
{
    const float am = tw_audio::masterVolume();
    const bool au = tw_audio::isMuted();
    if (!g_audioUiSeeded)
    {
        g_audioUiSeeded = true;
        g_audioUiMaster = am;
        g_audioUiMuted = au;
        g_v.masterVolume = am;
        g_v.muted = au;
        return;
    }
    // Master: whichever side moved since last frame wins.
    if (g_v.masterVolume != g_audioUiMaster)
    {
        tw_audio::setMasterVolume(g_v.masterVolume);
        g_audioUiMaster = g_v.masterVolume;
        OSG_NOTICE << "[Tidewater] audio: master = " << tw_audio::masterVolume()
                   << " (settings panel slider)" << std::endl;
    }
    else if (am != g_audioUiMaster)
    {
        g_v.masterVolume = am;
        g_audioUiMaster = am;
        OSG_NOTICE << "[Tidewater] audio: master = " << am << " (external, panel synced)"
                   << std::endl;
    }
    // Mute: same two-way handshake. twAudioToggleMute already logs the M-key press itself.
    if (g_v.muted != g_audioUiMuted)
    {
        tw_audio::setMuted(g_v.muted);
        g_audioUiMuted = g_v.muted;
        OSG_NOTICE << "[Tidewater] audio: mute = " << (tw_audio::isMuted() ? "on" : "off")
                   << " (settings panel toggle)" << std::endl;
    }
    else if (au != g_audioUiMuted)
    {
        g_v.muted = au;
        g_audioUiMuted = au;
        OSG_NOTICE << "[Tidewater] audio: mute = " << (au ? "on" : "off")
                   << " (M key, panel synced)" << std::endl;
    }
}
} // namespace tw_tune

// Forward declarations for TimeScaleHandler (defined much earlier in tidewater_main.cpp).
namespace tw_shell
{
static bool onKey(int key);
static bool startVisible();
static bool inputBlocked();
static void init(bool isShot);
static void frame(int frame);
static void dumpShot(const char* shotPrefix, int index);
static void shutdown();
static void splashStart(const char* assetDir, bool isShot, bool bakeOnly);
static void splashStatus(const char* what);
static void splashEnd();
// Window proc shared by the splash and the overlay; forward declared so the splash (which runs
// first, before the overlay exists) registers the class with the real proc. Registering the class
// with DefWindowProc for the splash left the overlay's clicks/hover going to the default proc.
static LRESULT CALLBACK overlayProc(HWND h, UINT m, WPARAM w, LPARAM l);
}

namespace tw_shell
{
using namespace Gdiplus;

// ---------------------------------------------------------------------------- palette
// ui.css: --tw-aqua #5fe3d4, --tw-sun #ffb86b, --tw-ink #eef6f8, --tw-ink-2/3/4, --tw-glass
// rgba(12,18,26,.62), --tw-line rgba(170,215,235,.12). The panel's C_* constants live in
// tw_tune; these are the shell's own copies (per-pixel alpha needs real alpha values, the DIB
// is premultiplied before UpdateLayeredWindow).
static Color col(int a, int r, int g, int b) { return Color((BYTE)a, (BYTE)r, (BYTE)g, (BYTE)b); }
static const Color AQUA    (255,  95, 227, 212);
static const Color AQUA_HI (255, 154, 245, 234);
static const Color AQUA_LO (255,  85, 220, 205);
static const Color SUN     (255, 255, 184, 107);
static const Color CORAL   (255, 255, 122, 133);
static const Color INK     (255, 238, 246, 248);
static const Color INK2    (255, 214, 228, 235);
static const Color INK3    (255, 156, 176, 188);
static const Color DARK    (255,   3,   7,  11);

// ---------------------------------------------------------------------------- geometry
// Logical pixels at 100% DPI; multiplied by g_s.scale. The HUD card is its own small layered
// window (so its periodic repaint costs a 326x122 UpdateLayeredWindow, not a full-screen one);
// start/help own the whole client rect; the photo hint is a small pill at the bottom.
static const int kHudW = 326, kHudH = 122, kHudX = 16, kHudY = 16;
// Wave 14 (ux5): HUD with the fps/CPU row hidden is shorter; the fps-only pill is its own small
// card (so "帧率浮层" can be on while the full HUD is off).
static const int kHudHNoFps = 90, kFpsW = 182, kFpsH = 40;
static const int kPhotoW = 200, kPhotoH = 40, kPhotoBottom = 56;
static const int kHelpW = 960, kHelpH = 464;

// ---------------------------------------------------------------------------- layer buffer
// 32bpp top-down DIB shared by the splash and the overlay. The GDI+ Graphics draws non-premultiplied
// ARGB into it; present() premultiplies in place and hands it to UpdateLayeredWindow(ULW_ALPHA).
// A buffer is only ever presented right after a fresh paint (the next present re-renders first),
// so the in-place premultiply is never applied twice.
struct LayerBuf
{
    HDC dc = 0;
    HBITMAP bmp = 0, old = 0;
    void* bits = 0;
    int w = 0, h = 0;
};

static void freeBuf(LayerBuf& b)
{
    if (b.bmp && b.dc) SelectObject(b.dc, b.old);
    if (b.bmp) DeleteObject(b.bmp);
    if (b.dc) DeleteDC(b.dc);
    b = LayerBuf();
}

static void clearBuf(LayerBuf& b)
{
    if (b.bits && b.w > 0 && b.h > 0) std::memset(b.bits, 0, (size_t)b.w * b.h * 4);
}

static bool ensureBuf(LayerBuf& b, int w, int h)
{
    if (w <= 0 || h <= 0) return false;
    if (b.dc && b.bits && b.w == w && b.h == h) return true;
    freeBuf(b);
    b.dc = CreateCompatibleDC(0);
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    b.bmp = CreateDIBSection(b.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    if (!b.bmp || !bits) { freeBuf(b); return false; }
    b.old = (HBITMAP)SelectObject(b.dc, b.bmp);
    b.bits = bits;
    b.w = w;
    b.h = h;
    return true;
}

static void present(LayerBuf& b, HWND hwnd, int screenX, int screenY)
{
    if (!b.dc || !b.bits || b.w <= 0 || b.h <= 0 || !hwnd) return;
    unsigned char* p = (unsigned char*)b.bits;
    const size_t n = (size_t)b.w * b.h;
    for (size_t i = 0; i < n; ++i, p += 4)
    {
        const unsigned a = p[3];
        if (a == 255) continue;
        if (a == 0) { p[0] = p[1] = p[2] = 0; continue; }
        p[0] = (unsigned char)(p[0] * a / 255);
        p[1] = (unsigned char)(p[1] * a / 255);
        p[2] = (unsigned char)(p[2] * a / 255);
    }
    POINT dst; dst.x = screenX; dst.y = screenY;
    SIZE sz; sz.cx = b.w; sz.cy = b.h;
    POINT src; src.x = 0; src.y = 0;
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    HDC screen = GetDC(0);
    UpdateLayeredWindow(hwnd, screen, &dst, &sz, b.dc, &src, 0, &bf, ULW_ALPHA);
    ReleaseDC(0, screen);
}

// High-resolution wall clock for the shell's own 2D cost log (TW_SHELL_LOG=1): a HUD repaint is a
// few milliseconds, below GetTickCount's ~15 ms granularity.
static double qpcMs()
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return 1000.0 * (double)c.QuadPart / (double)f.QuadPart;
}

// ---------------------------------------------------------------------------- fonts
struct Fonts
{
    FontFamily *seg = 0, *yahei = 0, *mono = 0;
    Font *brand = 0, *fps = 0, *unit = 0, *clock = 0, *hud = 0, *hudSmall = 0, *hudTiny = 0;
    Font *title = 0, *kicker = 0, *subtitle = 0, *cta = 0, *hint = 0, *version = 0;
    Font *helpTitle = 0, *helpSub = 0, *helpCol = 0, *helpRow = 0, *helpSmall = 0, *kbd = 0;
    Font *splashTitle = 0, *splashKicker = 0, *splashTag = 0, *splashStatus = 0, *splashSmall = 0;
};
static Fonts g_f;

struct State
{
    bool enabled = false, interactive = false, shotMode = false;
    bool startVisible = false, helpVisible = false, photo = false, hud = true;
    bool shown = false, clickThrough = true, dirty = true;
    bool hoverClose = false;
    HWND game = 0, hwnd = 0;
    float scale = 1.0f;
    int clientW = 0, clientH = 0, clientX = 0, clientY = 0;     // game client rect in screen px
    // current overlay target (buffer size + offset inside the game client + on-screen position)
    int offX = 0, offY = 0, bufW = 0, bufH = 0, tgtW = 0, tgtH = 0, tgtOffX = 0, tgtOffY = 0;
    bool tgtVisible = false;
    double lastHudPaint = 0.0, lastHudLog = 0.0;
    double paintMsSum = 0.0;
    int paintCount = 0;
    int frame = 0;
    RECT cardRect = { 0, 0, 0, 0 };
    RECT closeRect = { 0, 0, 0, 0 };
    LayerBuf buf;
    // Start-screen backdrop (keyart + scrims) rendered once per size. The text/CTA are drawn on
    // top every time; this keeps F1-over-start, hover and window-move repaints fast.
    Bitmap* startBg = 0;
    int startBgW = 0, startBgH = 0;
};
static State g_s;

struct Splash
{
    HWND hwnd = 0;
    int w = 0, h = 0;
    float progress = 0.04f;
    std::string status;
    std::string assetDir;
    bool active = false;
    LayerBuf buf;
    // keyart + scrims rendered once (the status/progress text is redrawn on top per stage update).
    Bitmap* bg = 0;
    int bgW = 0, bgH = 0;
    double lastPaint = 0.0;
};
static Splash g_sp;

static Image* g_keyart = 0;
static bool g_keyartTried = false;

static void ensureFonts();
static void ensureKeyart(const std::string& assetDir);
static void paintAll(Graphics& g, int w, int h);
static void paintSplash(Graphics& g, int w, int h);
static void paintOverlayNow();
static void paintSplashNow();

static std::wstring W(const char* s)
{
    if (!s || !*s) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, 0, 0);
    std::wstring w((size_t)(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

static Font* makeFont(FontFamily* fam, float px, int style)
{
    return new Font(fam, px * g_s.scale, style, UnitPixel);
}

static void ensureFonts()
{
    if (g_f.brand) return;
    const wchar_t* cjk[] = { L"Microsoft YaHei UI", L"Microsoft YaHei", L"微软雅黑",
                             L"Noto Sans CJK SC", L"SimHei", L"Tahoma" };
    for (size_t i = 0; i < sizeof(cjk) / sizeof(cjk[0]); ++i)
    {
        g_f.yahei = new FontFamily(cjk[i]);
        if (g_f.yahei->IsAvailable()) break;
        delete g_f.yahei;
        g_f.yahei = 0;
    }
    if (!g_f.yahei) g_f.yahei = new FontFamily(L"Tahoma");
    g_f.seg = new FontFamily(L"Segoe UI");
    if (!g_f.seg->IsAvailable()) { delete g_f.seg; g_f.seg = new FontFamily(L"Tahoma"); }
    g_f.mono = new FontFamily(L"Consolas");
    if (!g_f.mono->IsAvailable()) { delete g_f.mono; g_f.mono = g_f.yahei; }

    g_f.brand    = makeFont(g_f.seg, 10.0f, FontStyleBold);
    g_f.fps      = makeFont(g_f.mono, 31.0f, FontStyleBold);
    g_f.unit     = makeFont(g_f.mono, 11.0f, FontStyleRegular);
    g_f.clock    = makeFont(g_f.mono, 13.0f, FontStyleBold);
    g_f.hud      = makeFont(g_f.yahei, 13.0f, FontStyleRegular);
    g_f.hudSmall = makeFont(g_f.yahei, 10.5f, FontStyleRegular);
    g_f.hudTiny  = makeFont(g_f.yahei, 10.0f, FontStyleRegular);
    g_f.title    = makeFont(g_f.seg, 92.0f, FontStyleBold);
    g_f.kicker   = makeFont(g_f.seg, 12.5f, FontStyleBold);
    g_f.subtitle = makeFont(g_f.yahei, 17.5f, FontStyleRegular);
    g_f.cta      = makeFont(g_f.seg, 15.5f, FontStyleBold);
    g_f.hint     = makeFont(g_f.yahei, 11.5f, FontStyleRegular);
    g_f.version  = makeFont(g_f.seg, 10.0f, FontStyleBold);
    g_f.helpTitle = makeFont(g_f.seg, 23.0f, FontStyleBold);
    g_f.helpSub   = makeFont(g_f.yahei, 11.5f, FontStyleRegular);
    g_f.helpCol   = makeFont(g_f.seg, 10.5f, FontStyleBold);
    g_f.helpRow   = makeFont(g_f.yahei, 12.0f, FontStyleRegular);
    g_f.helpSmall = makeFont(g_f.yahei, 10.5f, FontStyleRegular);
    g_f.kbd       = makeFont(g_f.mono, 10.5f, FontStyleBold);
    g_f.splashTitle  = makeFont(g_f.seg, 118.0f, FontStyleBold);
    g_f.splashKicker = makeFont(g_f.seg, 13.0f, FontStyleBold);
    g_f.splashTag    = makeFont(g_f.yahei, 17.0f, FontStyleRegular);
    g_f.splashStatus = makeFont(g_f.yahei, 14.0f, FontStyleRegular);
    g_f.splashSmall  = makeFont(g_f.yahei, 11.0f, FontStyleRegular);
}

static float dpiScale()
{
    HDC screen = GetDC(0);
    float s = GetDeviceCaps(screen, LOGPIXELSY) / 96.0f;
    ReleaseDC(0, screen);
    return std::max(1.0f, s);
}

// ---------------------------------------------------------------------------- drawing helpers
static GraphicsPath* roundPath(const RectF& rc, float r)
{
    GraphicsPath* p = new GraphicsPath;
    float d = r * 2.0f;
    const float maxR = std::min(rc.Width, rc.Height) * 0.5f;
    if (r > maxR) { r = maxR; d = r * 2.0f; }
    p->AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
    p->AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
    p->AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
    p->AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
    p->CloseFigure();
    return p;
}

static void fillRound(Graphics& g, float x, float y, float w, float h, float r, const Color& c)
{
    GraphicsPath* p = roundPath(RectF(x, y, w, h), r);
    SolidBrush br(c);
    g.FillPath(&br, p);
    delete p;
}

static void strokeRound(Graphics& g, float x, float y, float w, float h, float r,
                        const Color& c, float width)
{
    GraphicsPath* p = roundPath(RectF(x, y, w, h), r);
    Pen pen(c, width);
    g.DrawPath(&pen, p);
    delete p;
}

static void drawText(Graphics& g, Font* f, const std::wstring& s, float x, float y, float w,
                     float h, const Color& c, StringAlignment ha = StringAlignmentNear)
{
    if (s.empty()) return;
    SolidBrush br(c);
    StringFormat sf;
    sf.SetAlignment(ha);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(s.c_str(), -1, f, RectF(x, y, w, h), &sf, &br);
}

static void drawTextUtf8(Graphics& g, Font* f, const char* s, float x, float y, float w, float h,
                         const Color& c, StringAlignment ha = StringAlignmentNear)
{
    drawText(g, f, W(s), x, y, w, h, c, ha);
}

static void line(Graphics& g, float x0, float y0, float x1, float y1, const Color& c, float w)
{
    Pen p(c, w);
    g.DrawLine(&p, (REAL)x0, (REAL)y0, (REAL)x1, (REAL)y1);
}

// Letter-spaced caps (ui.css: letter-spacing .3em on the title, .34em on the kicker, .42em on the
// start title). GDI+ DrawString has no character spacing, so each glyph is placed by hand. The
// advance is a cap-width estimate (Segoe UI caps average 0.64 em) + tracking; the strings that use
// this helper are all upper-case Latin, so no glyph measurement is needed.
static void drawSpaced(Graphics& g, Font* f, const char* utf8, float x, float y, float h,
                       float tracking, const Color& c, int align, bool shadow = false)
{
    const std::wstring s = W(utf8);
    if (s.empty()) return;
    const float u = g_s.scale;
    const float size = f->GetSize();
    float total = 0.0f;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const bool sp = (s[i] == L' ');
        const bool dot = (s[i] == L'\u00b7');
        total += (sp ? size * 0.36f : (dot ? size * 0.30f : size * 0.64f)) + tracking * u;
    }
    total -= tracking * u;
    float px = x;
    if (align == 1) px = x - total * 0.5f;
    else if (align == 2) px = x - total;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const bool sp = (s[i] == L' ');
        const bool dot = (s[i] == L'\u00b7');
        const float adv = (sp ? size * 0.36f : (dot ? size * 0.30f : size * 0.64f)) + tracking * u;
        if (!sp)
        {
            if (shadow) drawText(g, f, std::wstring(1, s[i]), px + 2.0f * u, y + 3.0f * u,
                                 adv + 12.0f * u, h, col(120, 0, 0, 0));
            drawText(g, f, std::wstring(1, s[i]), px, y, adv + 12.0f * u, h, c);
        }
        px += adv;
    }
}

// Soft dark text over the keyart: a one-off shadow keeps the warm title legible on a bright sky.
static void drawTextShadow(Graphics& g, Font* f, const std::wstring& s, float x, float y,
                           float w, float h, const Color& c, StringAlignment ha,
                           float dx, float dy, int shadowAlpha)
{
    drawText(g, f, s, x + dx, y + dy, w, h, col(shadowAlpha, 0, 0, 0), ha);
    drawText(g, f, s, x, y, w, h, c, ha);
}

static void linearScrim(Graphics& g, float x, float y, float w, float h, bool vertical,
                        const Color* cols, const REAL* pos, int n)
{
    if (n < 2) return;
    LinearGradientBrush br(RectF(x, y, w, h), cols[0], cols[n - 1],
                           vertical ? LinearGradientModeVertical : LinearGradientModeHorizontal);
    br.SetInterpolationColors(cols, pos, n);
    g.FillRectangle(&br, x, y, w, h);
}

static void drawKeyart(Graphics& g, int w, int h)
{
    if (!g_keyart)
    {
        LinearGradientBrush br(RectF(0, 0, (float)w, (float)h),
                               col(255, 14, 44, 62), col(255, 4, 10, 16),
                               LinearGradientModeVertical);
        g.FillRectangle(&br, 0, 0, w, h);
        return;
    }
    const float iw = (float)g_keyart->GetWidth(), ih = (float)g_keyart->GetHeight();
    if (iw <= 0 || ih <= 0) return;
    const float sc = std::max((float)w / iw, (float)h / ih);   // cover
    const float sw = (float)w / sc, sh = (float)h / sc;
    // object-position: 60% 50% (ui.css .loader-art) keeps the sun / pier in frame on wide windows.
    const float sx = std::max(0.0f, (iw - sw) * 0.60f);
    const float sy = std::max(0.0f, (ih - sh) * 0.50f);
    // 1:1 (the 2560x1440 keyart on a 2560-wide client) is a plain blit; anything else is resampled
    // with the bilinear filter -- GDI+'s high-quality bicubic cost ~0.5 s on this 3 MP scale and
    // the visual difference at 0.6x-1.2x is negligible.
    const bool oneToOne = std::fabs(sc - 1.0f) < 0.002f;
    g.SetInterpolationMode(oneToOne ? InterpolationModeNearestNeighbor : InterpolationModeHighQualityBilinear);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(g_keyart, RectF(0, 0, (float)w, (float)h), sx, sy, sw, sh, UnitPixel);
}

// The loader/start scrim (ui.css .loader-scrim): dark at the bottom and the left where the copy
// sits, the sky left open, plus a faint radial vignette.
static void drawKeyartScrim(Graphics& g, int w, int h)
{
    {
        Color c[4] = { col(0, 3, 7, 11), col(64, 3, 7, 11), col(166, 3, 7, 11), col(238, 3, 7, 11) };
        REAL p[4] = { 0.0f, 0.32f, 0.66f, 1.0f };
        linearScrim(g, 0, 0, (float)w, (float)h, true, c, p, 4);
    }
    {
        Color c[3] = { col(140, 3, 7, 11), col(46, 3, 7, 11), col(0, 3, 7, 11) };
        REAL p[3] = { 0.0f, 0.42f, 0.72f };
        linearScrim(g, 0, 0, (float)w, (float)h, false, c, p, 3);
    }
    // Vignette. ui.css uses radial-gradient(140% 90% at 50% 45%, transparent 55%, rgba(0,0,0,.45)
    // 100%); GDI+'s PathGradientBrush on a 1.4x ellipse left hard corner wedges on this driver, so
    // the same read is done with two horizontal ramps + the top ramp above: dark toward both
    // sides, clean sky in the middle.
    {
        Color c[4] = { col(105, 0, 0, 0), col(0, 0, 0, 0), col(0, 0, 0, 0), col(95, 0, 0, 0) };
        REAL p[4] = { 0.0f, 0.34f, 0.66f, 1.0f };
        linearScrim(g, 0, 0, (float)w, (float)h, false, c, p, 4);
    }
}

// Small wave emblem above the start title (reference brandMark( 'tw-start-mark' )). Drawn, not
// loaded: the shell ships no icon assets beyond the keyart.
static void drawBrandMark(Graphics& g, float cx, float cy, float r, float u)
{
    Pen ring(col(210, 150, 235, 225), 1.5f * u);
    ring.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawEllipse(&ring, cx - r, cy - r, r * 2.0f, r * 2.0f);
    SolidBrush sun(SUN);
    g.FillEllipse(&sun, cx + r * 0.16f, cy - r * 0.56f, r * 0.30f, r * 0.30f);
    Pen wave(AQUA, 2.0f * u);
    wave.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    for (int k = 0; k < 2; ++k)
    {
        const float yy = cy + r * (-0.08f + 0.34f * k);
        GraphicsPath p;
        p.AddBezier(cx - r * 0.56f, yy, cx - r * 0.32f, yy - r * 0.30f, cx - r * 0.08f, yy + r * 0.30f,
                    cx + r * 0.16f, yy);
        p.AddBezier(cx + r * 0.16f, yy, cx + r * 0.36f, yy - r * 0.30f, cx + r * 0.50f, yy + r * 0.22f,
                    cx + r * 0.58f, yy);
        g.DrawPath(&wave, &p);
    }
}

// Keyboard keycap. Width is estimated from the Consolas advance (0.62 em) so caps line up without
// a measure pass; all labels are ASCII (WASD / Mouse / Shift / Space / F1 / Esc / +/- / 0 ...).
static float kbdW(Font* f, const char* label, float u)
{
    const float sz = f->GetSize();
    return (float)std::strlen(label) * sz * 0.62f + 14.0f * u;
}

static float drawKbds(Graphics& g, const char* const* keys, int n, float x, float cy, float u,
                      const Color& labelCol)
{
    const float h = 21.0f * u;
    float px = x;
    for (int k = 0; k < n; ++k)
    {
        const float w = kbdW(g_f.kbd, keys[k], u);
        const float y = cy - h * 0.5f;
        fillRound(g, px, y, w, h, 5.0f * u, col(225, 30, 38, 48));
        strokeRound(g, px + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 5.0f * u, col(255, 58, 74, 88), 1.0f);
        drawTextUtf8(g, g_f.kbd, keys[k], px, y, w, h, labelCol, StringAlignmentCenter);
        px += w + 3.0f * u;
    }
    return px - x - (n > 0 ? 3.0f * u : 0.0f);
}

// ---------------------------------------------------------------------------- state helpers
static const char* modeName()
{
    // The single place the HUD learns the traversal mode. twPlayer::g_s.mode is 0 walk / 1 swim /
    // 2 deck / 3 boat (helm) since N8 (player.inc / boat_controller.inc); free camera is its own
    // flag. TW_BOAT_DRIVE=1 can still drive from the walker (no player mode change), so the boat's
    // own keysDrive flag is the fallback for that path. Extend here if another mode is added.
    if (tw_tune::g_v.debugCam) return "环绕相机";
    if (!twPlayer::g_active) return "相机";
    if (twPlayer::g_s.freeCam) return "自由相机";
    if (twPlayer::g_s.mode == 3) return "驾驶";
    if (twPlayer::g_s.mode == 2) return "甲板";
    if (twBoat::g_b.keysDrive && twBoat::g_b.driven) return "驾驶";
    if (twPlayer::g_s.mode == 1) return "游泳";
    return "行走";
}

static void startGame(const char* how)
{
    if (!g_s.startVisible || g_s.helpVisible) return;
    g_s.startVisible = false;
    g_s.hoverClose = false;
    g_s.dirty = true;
    OSG_NOTICE << "[Tidewater] shell: start hidden (" << how
               << "); game input enabled" << std::endl;
}

static void closeHelp(const char* how)
{
    if (!g_s.helpVisible) return;
    g_s.helpVisible = false;
    g_s.hoverClose = false;
    g_s.dirty = true;
    OSG_NOTICE << "[Tidewater] shell: controls hidden (" << how << ")"
               << (g_s.startVisible ? " -- back to start" : "") << std::endl;
}

static void showHelp(const char* how)
{
    if (g_s.photo || g_s.helpVisible) return;
    g_s.helpVisible = true;
    g_s.hoverClose = false;
    g_s.dirty = true;
    OSG_NOTICE << "[Tidewater] shell: controls shown (" << how << ")" << std::endl;
}

static void setPhoto(bool on, const char* how)
{
    if (on == g_s.photo) return;
    if (on && g_s.startVisible)
    {
        OSG_NOTICE << "[Tidewater] shell: photo mode ignored while the start screen is up" << std::endl;
        return;
    }
    g_s.photo = on;
    if (on)
    {
        g_s.helpVisible = false;
        g_s.hoverClose = false;
        tw_tune::hide();           // photo mode hides the settings panel (reference is-photo)
    }
    g_s.dirty = true;
    OSG_NOTICE << "[Tidewater] shell: photo mode " << (on ? "on" : "off") << " (" << how << ")"
               << (on ? " -- HUD, panel and hints hidden; P or Esc exits" : "") << std::endl;
}

static bool startVisible() { return g_s.enabled && g_s.startVisible; }
static bool inputBlocked() { return g_s.enabled && g_s.startVisible; }

// Wave 14 (ux5): HUD / fps-overlay selection. 2 = full HUD, 1 = fps/CPU pill only, 0 = nothing.
// The panel's HUD/浮层 toggles write tw_tune::g_v.showHud/showFps; start / help / photo always win
// (the photo mode, like --shot, hides every overlay element).
static int hudMode()
{
    if (g_s.startVisible || g_s.helpVisible || g_s.photo) return 0;
    if (tw_tune::g_v.showHud) return 2;
    if (tw_tune::g_v.showFps) return 1;
    return 0;
}

// ---------------------------------------------------------------------------- key entry point
// Called first from TimeScaleHandler::handle for every KEYDOWN. Returning true consumes the key;
// false lets the existing H/T/M/+/-/0 branches run (and lets space jump, Esc release the mouse).
static bool onKey(int k)
{
    if (!g_s.enabled) return false;
    const int ESC = osgGA::GUIEventAdapter::KEY_Escape;
    const int F1 = osgGA::GUIEventAdapter::KEY_F1;
    const int RET = osgGA::GUIEventAdapter::KEY_Return;
    const int SPC = osgGA::GUIEventAdapter::KEY_Space;
    const bool enter = (k == RET);
    const bool space = (k == SPC || k == ' ');
    const bool f1 = (k == F1);
    const bool question = (k == '?' || k == osgGA::GUIEventAdapter::KEY_Question);
    const bool photoKey = (k == 'p' || k == 'P');
    const bool helpKey = (k == 'h' || k == 'H');

    if (enter || space)
    {
        if (g_s.helpVisible) { closeHelp(enter ? "Enter" : "Space"); return true; }
        if (g_s.startVisible) { startGame(enter ? "Enter" : "Space"); return true; }
        if (enter) return true;       // nothing else uses Enter; kept out of the player's way
        return false;                 // Space still jumps / swims up in game
    }
    if (k == ESC)
    {
        if (g_s.helpVisible) { closeHelp("Esc"); return true; }
        if (g_s.photo) { setPhoto(false, "Esc"); return true; }
        if (g_s.startVisible) return true;   // no-op; one way to leave the start screen
        // Wave 14 (ux5): Esc order = help -> photo -> panel -> release the mouse. Closing the panel
        // here consumes the key, so the player does NOT also drop the capture in the same press;
        // the next Esc (panel hidden) falls through and releases the mouse.
        if (tw_tune::panelVisible()) { tw_tune::hide("Esc"); return true; }
        return false;                        // player Input releases the mouse on Esc
    }
    // Wave 14 (ux5): Tab cycles the settings pages while the panel is open (Shift+Tab backwards);
    // consumed so it never reaches the player. Without the panel the key is left alone.
    if (k == osgGA::GUIEventAdapter::KEY_Tab)
    {
        if (tw_tune::panelVisible())
        {
            const bool back = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            tw_tune::panelNextTab(back ? -1 : 1);
            return true;
        }
        return false;
    }
    if (f1 || question)
    {
        if (g_s.photo)
        {
            OSG_NOTICE << "[Tidewater] shell: controls are hidden in photo mode (P or Esc exits)"
                       << std::endl;
            return true;
        }
        if (g_s.helpVisible) closeHelp(f1 ? "F1" : "?");
        else showHelp(f1 ? "F1" : "?");
        return true;
    }
    if (photoKey)
    {
        setPhoto(!g_s.photo, "P");
        return true;
    }
    if (helpKey)
    {
        // H is TimeScaleHandler's toggle. Block it while the start screen covers the panel or in
        // photo mode (where the panel is hidden); when help is open over the game, close it first
        // and let H open the settings panel.
        if (g_s.startVisible)
        {
            OSG_NOTICE << "[Tidewater] shell: H ignored while the start screen is up "
                          "(click / Enter / Space starts)" << std::endl;
            return true;
        }
        if (g_s.photo) return true;
        if (g_s.helpVisible) closeHelp("H");
        return false;
    }
    return false;
}

// ---------------------------------------------------------------------------- HUD
// Idle key hints. Short enough for the 326 px card (internal text width 294 px) and mode-aware, so
// the Shift / Space hints the playtest asked for are visible without crowding H / F1 / P; a player
// interaction prompt replaces the whole row (see paintHud).
static const char* idleHint()
{
    if (twPlayer::g_active && twPlayer::g_s.mode == 1)
        return "Shift 快游 · 空格 上浮 · H 设置 · F1 控制 · P 拍照";
    if (twPlayer::g_active && (twPlayer::g_s.mode == 2 || twPlayer::g_s.mode == 3))
        return "E 交互 · V 视角 · H 设置 · F1 控制 · P 拍照";
    return "Shift 奔跑 · 空格 跳 · H 设置 · F1 控制 · P 拍照";
}

static void paintHud(Graphics& g, int w, int h)
{
    const float u = g_s.scale;
    const float Wd = (float)w, Hd = (float)h;
    const bool withFps = tw_tune::g_v.showFps;
    {
        // dark glass card; the window is exactly the card, so rounded corners are real alpha 0
        fillRound(g, 0.5f, 0.5f, Wd - 1.0f, Hd - 1.0f, 13.0f * u, col(222, 10, 16, 23));
        strokeRound(g, 0.5f, 0.5f, Wd - 1.0f, Hd - 1.0f, 13.0f * u, col(82, 150, 205, 225), 1.0f);
        line(g, 16.0f * u, 1.5f * u, Wd - 16.0f * u, 1.5f * u, col(26, 255, 255, 255), 1.0f);
    }
    // brand, top-left
    drawSpaced(g, g_f.brand, "TIDEWATER", 16.0f * u, 8.0f * u, 18.0f * u, 2.6f,
               col(235, 130, 228, 218), 0);
    // clock (16.2 h -> 16:12 in the reference's own format), paused marker in the sun colour
    {
        int mins = (int)std::floor(tw_tune::g_v.timeOfDay * 60.0f + 0.5f);
        char clock[16];
        std::snprintf(clock, sizeof(clock), "%02d:%02d", (mins / 60) % 24, mins % 60);
        drawTextUtf8(g, g_f.clock, clock, Wd - 16.0f * u - 62.0f * u, 7.0f * u, 62.0f * u,
                     22.0f * u, INK, StringAlignmentFar);
        if (!tw_tune::g_v.advance)
            drawTextUtf8(g, g_f.hudTiny, "暂停", Wd - 16.0f * u - 62.0f * u - 38.0f * u,
                         9.0f * u, 36.0f * u, 18.0f * u, SUN, StringAlignmentFar);
    }
    // FPS: big number in the level colour, unit beside it, CPU cost right aligned on the same row.
    // Hidden when the panel's 帧率/CPU 浮层 toggle is off (the card then shrinks to kHudHNoFps).
    if (withFps)
    {
        const int fpsInt = (int)(g_fps + 0.5f);
        const bool have = g_fps > 0.5f;
        char fps[16];
        if (have) std::snprintf(fps, sizeof(fps), "%d", fpsInt);
        else std::snprintf(fps, sizeof(fps), "--");
        Color fc = INK3;
        if (have) fc = (g_fps >= 50.0f) ? AQUA : (g_fps >= 30.0f ? SUN : CORAL);
        drawTextUtf8(g, g_f.fps, fps, 16.0f * u, 26.0f * u, 62.0f * u, 40.0f * u, fc,
                     StringAlignmentFar);
        drawTextUtf8(g, g_f.unit, "fps", 82.0f * u, 44.0f * u, 34.0f * u, 18.0f * u, INK3);
        char cpu[40];
        std::snprintf(cpu, sizeof(cpu), "CPU %.1f ms", g_cpuMs);
        drawTextUtf8(g, g_f.unit, cpu, Wd - 16.0f * u - 110.0f * u, 47.0f * u, 110.0f * u,
                     18.0f * u, col(220, 150, 170, 180), StringAlignmentFar);
    }
    // mode row: aqua dot + Chinese mode name; muted marker on the right (M key state).
    {
        const float my = (withFps ? 69.0f : 27.0f) * u;
        SolidBrush dot(AQUA);
        const float dy = my + 11.0f * u;
        g.FillEllipse(&dot, 18.0f * u, dy, 6.0f * u, 6.0f * u);
        drawTextUtf8(g, g_f.hud, modeName(), 30.0f * u, my, 190.0f * u, 26.0f * u, INK);
        if (tw_audio::isMuted())
            drawTextUtf8(g, g_f.hudSmall, "静音", Wd - 16.0f * u - 42.0f * u, my + 2.0f * u,
                         42.0f * u, 22.0f * u, SUN, StringAlignmentFar);
    }
    // key hints, bottom row
    const float ly = Hd - 28.0f * u, hy = Hd - 26.0f * u, py = Hd - 32.0f * u;
    line(g, 16.0f * u, ly, Wd - 16.0f * u, ly, col(40, 80, 110, 125), 1.0f);
    // M2 N8: when the player has an interaction prompt ("E Board boat", "E Take helm", ...) it
    // replaces the key hints in the bottom row; the pill is the only place the player learns that
    // E does something here. Falls back to the idle hints otherwise.
    // Wave 14 (ux5): the prompt is now a real aqua pill with the larger HUD font, so "E Step
    // ashore" / "E Take the helm" read clearly against bright sand / water; the priority order
    // (near helm > step ashore > jump overboard) lives in boat_controller.inc.
    if (twPlayer::g_s.prompt[0])
    {
        const std::string pr = twPlayer::g_s.prompt;
        fillRound(g, 12.0f * u, py, Wd - 24.0f * u, 27.0f * u, 9.0f * u, col(234, 12, 40, 44));
        strokeRound(g, 12.5f * u, py + 0.5f * u, Wd - 25.0f * u, 26.0f * u, 9.0f * u,
                    col(214, 74, 190, 184), 1.0f);
        drawTextUtf8(g, g_f.hud, pr.c_str(), 16.0f * u, py + 2.0f * u,
                     Wd - 32.0f * u, 24.0f * u, AQUA_HI, StringAlignmentCenter);
    }
    else
        drawTextUtf8(g, g_f.hudSmall, idleHint(), 16.0f * u, hy,
                     Wd - 32.0f * u, 20.0f * u, col(228, 170, 190, 200), StringAlignmentCenter);
}

// FPS / CPU only pill: used when "HUD 显示" is off but "帧率 / CPU 浮层" is on. Same 326-wide glass
// look, just the two live numbers; 182x40 at the same top-left anchor as the full card.
static void paintFpsPill(Graphics& g, int w, int h)
{
    const float u = g_s.scale;
    const float Wd = (float)w, Hd = (float)h;
    fillRound(g, 0.5f, 0.5f, Wd - 1.0f, Hd - 1.0f, 12.0f * u, col(222, 10, 16, 23));
    strokeRound(g, 0.5f, 0.5f, Wd - 1.0f, Hd - 1.0f, 12.0f * u, col(82, 150, 205, 225), 1.0f);
    line(g, 12.0f * u, 1.5f * u, Wd - 12.0f * u, 1.5f * u, col(26, 255, 255, 255), 1.0f);
    const int fpsInt = (int)(g_fps + 0.5f);
    const bool have = g_fps > 0.5f;
    char fps[24];
    if (have) std::snprintf(fps, sizeof(fps), "%d fps", fpsInt);
    else std::snprintf(fps, sizeof(fps), "-- fps");
    Color fc = INK3;
    if (have) fc = (g_fps >= 50.0f) ? AQUA : (g_fps >= 30.0f ? SUN : CORAL);
    drawTextUtf8(g, g_f.hud, fps, 14.0f * u, 7.0f * u, 74.0f * u, 26.0f * u, fc);
    char cpu[40];
    std::snprintf(cpu, sizeof(cpu), "CPU %.1f ms", g_cpuMs);
    drawTextUtf8(g, g_f.hudSmall, cpu, Wd - 14.0f * u - 92.0f * u, 12.0f * u, 92.0f * u,
                 20.0f * u, col(220, 170, 190, 200), StringAlignmentFar);
}

static void paintPhoto(Graphics& g, int w, int h)
{
    const float u = g_s.scale;
    const float Wd = (float)w, Hd = (float)h;
    fillRound(g, 0.5f, 0.5f, Wd - 1.0f, Hd - 1.0f, 20.0f * u, col(222, 10, 16, 23));
    strokeRound(g, 0.5f, 0.5f, Wd - 1.0f, Hd - 1.0f, 20.0f * u, col(84, 150, 205, 225), 1.0f);
    const char* key[] = { "P" };
    drawKbds(g, key, 1, 14.0f * u, Hd * 0.5f, u, INK);
    drawTextUtf8(g, g_f.hud, "Exit photo mode", 48.0f * u, 0.0f, Wd - 58.0f * u, Hd, INK);
}

// ---------------------------------------------------------------------------- start overlay
static void paintStart(Graphics& g, int w, int h)
{
    const float u = g_s.scale;
    const float Wd = (float)w, Hd = (float)h;
    const float cx = Wd * 0.5f;
    const float cy = Hd * 0.45f;

    // Backdrop: keyart + scrims, rendered into a cached bitmap once per size (the GDI+ bicubic
    // cover-scale is the expensive part of this screen; the text below is cheap even when help or
    // a hover repaints the overlay).
    if (!g_s.startBg || g_s.startBgW != w || g_s.startBgH != h)
    {
        delete g_s.startBg;
        g_s.startBg = new Bitmap(w, h, PixelFormat32bppARGB);
        Graphics cg(g_s.startBg);
        cg.SetSmoothingMode(SmoothingModeAntiAlias);
        cg.SetTextRenderingHint(TextRenderingHintAntiAlias);
        cg.SetPixelOffsetMode(PixelOffsetModeHalf);
        cg.SetCompositingQuality(CompositingQualityHighQuality);
        cg.SetCompositingMode(CompositingModeSourceOver);
        cg.Clear(col(0, 0, 0, 0));
        drawKeyart(cg, w, h);
        drawKeyartScrim(cg, w, h);
        cg.Flush(FlushIntentionSync);
        g_s.startBgW = w;
        g_s.startBgH = h;
    }
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.DrawImage(g_s.startBg, RectF(0.0f, 0.0f, (float)w, (float)h), 0, 0, (float)w, (float)h,
                UnitPixel);
    g.SetInterpolationMode(InterpolationModeDefault);

    drawBrandMark(g, cx, cy - 198.0f * u, 25.0f * u, u);
    drawSpaced(g, g_f.kicker, "AN ISLAND FISHING GAME", cx, cy - 158.0f * u, 20.0f * u, 4.2f,
               SUN, 1, true);
    drawSpaced(g, g_f.title, "TIDEWATER", cx, cy - 118.0f * u, 108.0f * u, 24.0f,
               col(255, 251, 244, 230), 1, true);

    // subtitle: two lines, the reference tagline adapted to what M2 actually contains (walk, swim,
    // boat, reef). The reference's "sell your catch to Joe" is an M3 game-layer promise.
    drawTextShadow(g, g_f.subtitle, W("潮起潮落，驾船出海，在礁石与深水之间漫游。"),
                   cx - 420.0f * u, cy + 8.0f * u, 840.0f * u, 26.0f * u,
                   col(236, 242, 247, 250), StringAlignmentCenter, 0.0f, 2.0f * u, 150);
    drawTextShadow(g, g_f.subtitle, W("赶在日落之前，把这座小岛看个够。"),
                   cx - 420.0f * u, cy + 36.0f * u, 840.0f * u, 26.0f * u,
                   col(230, 242, 247, 250), StringAlignmentCenter, 0.0f, 2.0f * u, 150);

    // CTA pill (ui.css .tw-start-cta): aqua gradient, dark ink, soft shadow + pulse ring.
    {
        const float bw = 300.0f * u, bh = 52.0f * u;
        const float bx = cx - bw * 0.5f, by = cy + 84.0f * u;
        fillRound(g, bx + 1.0f * u, by + 4.0f * u, bw, bh, bh * 0.5f, col(90, 0, 0, 0));
        strokeRound(g, bx - 5.0f * u, by - 5.0f * u, bw + 10.0f * u, bh + 10.0f * u, (bh + 10.0f * u) * 0.5f,
                    col(70, 95, 227, 212), 1.5f * u);
        GraphicsPath* p = roundPath(RectF(bx, by, bw, bh), bh * 0.5f);
        LinearGradientBrush br(RectF(bx, by, bw, bh), AQUA_HI, AQUA_LO, LinearGradientModeVertical);
        g.FillPath(&br, p);
        delete p;
        line(g, bx + 18.0f * u, by + 1.6f * u, bx + bw - 18.0f * u, by + 1.6f * u, col(120, 255, 255, 255), 1.2f * u);
        drawTextUtf8(g, g_f.cta, "Click / Enter / Space to start", bx, by, bw, bh, col(255, 3, 32, 28),
                     StringAlignmentCenter);
    }

    // Wave 14 (ux5): a one-line Chinese caption right under the CTA so "Enter / Space / 点击开始" is
    // unambiguous for a Chinese player; the English CTA pill is kept exactly as before.
    drawTextShadow(g, g_f.hint, W("点击画面，或按 Enter / Space 开始"),
                   cx - 230.0f * u, cy + 141.0f * u, 460.0f * u, 20.0f * u,
                   col(242, 248, 252, 253), StringAlignmentCenter, 0.0f, 2.0f * u, 160);

    // key hints bar (ui.css .tw-start-keys): dark glass behind the hints because the scene behind
    // them is bright sand/sky. Wave 14 (ux5): two short lines — movement / interaction first, then
    // the "after you start" keys (H settings, F1 sheet, P photo, F free camera, Esc releases mouse).
    {
        const float bw = 620.0f * u, bh = 58.0f * u;
        const float bx = cx - bw * 0.5f, by = cy + 162.0f * u;
        fillRound(g, bx, by, bw, bh, 14.0f * u, col(112, 8, 14, 22));
        strokeRound(g, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, 14.0f * u, col(26, 255, 255, 255), 1.0f);
        drawTextUtf8(g, g_f.hint, "WASD 移动 · 鼠标 视角 · Shift 奔跑 · 空格 跳/上浮 · E 交互",
                     bx, by + 6.0f * u, bw, 22.0f * u, col(238, 242, 247, 250), StringAlignmentCenter);
        drawTextUtf8(g, g_f.hint, "开始后：H 设置 · F1 控制表 · P 拍照 · F 自由相机 · Esc 释放鼠标",
                     bx, by + 30.0f * u, bw, 22.0f * u, col(212, 226, 235, 240), StringAlignmentCenter);
    }

    // version + F1 hint, bottom corners
    drawSpaced(g, g_f.version, "TIDEWATER · M2 · v0.9", 32.0f * u, Hd - 44.0f * u, 20.0f * u, 2.6f,
               col(190, 206, 224, 232), 0);
    {
        const char* f1[] = { "F1" };
        const float kw = kbdW(g_f.kbd, "F1", u);
        const float x0 = Wd - 32.0f * u - (kw + 8.0f * u + 54.0f * u);
        drawKbds(g, f1, 1, x0, Hd - 34.0f * u, u, INK2);
        drawTextUtf8(g, g_f.hint, "控制表", x0 + kw + 8.0f * u, Hd - 44.0f * u, 54.0f * u,
                     20.0f * u, col(205, 214, 228, 235));
    }
}

// ---------------------------------------------------------------------------- controls sheet
struct HelpRow { const char* keys[4]; int nkeys; const char* text; };

static const HelpRow kHelpMove[] = {
    { { "W", "A", "S", "D" }, 4, "行走 / 游泳" },
    { { "Mouse" }, 1, "视角（点击抓取）" },
    { { "Shift" }, 1, "奔跑 / 船加速" },
    { { "Space" }, 1, "跳跃 / 上浮" },
    { { "C" }, 1, "下蹲 / 下潜" },
    { { "F" }, 1, "自由相机" },
};
static const HelpRow kHelpInteract[] = {
    { { "E" }, 1, "上船 / 掌舵 / 上岸" },
    { { "V" }, 1, "船只视角（一 / 三人称）" },
    { { "L" }, 1, "手电筒" },
    { { "T" }, 1, "暂停时间" },
    { { "M" }, 1, "静音" },
    { { "+/-" }, 1, "时间流速" },
    { { "0" }, 1, "重置时间流速" },
};
static const HelpRow kHelpUi[] = {
    { { "H" }, 1, "设置面板" },
    { { "Tab", "Shift+Tab" }, 2, "切换设置页" },
    { { "P" }, 1, "拍照（隐藏界面）" },
    { { "F1", "?" }, 2, "本控制表" },
    { { "F11", "Alt+Enter" }, 2, "切换全屏" },
    { { "Esc" }, 1, "关闭面板 / 控制表 / 拍照" },
    { { "Esc" }, 1, "释放鼠标（游戏中）" },
};

static void paintHelp(Graphics& g, int w, int h)
{
    const float u = g_s.scale;
    const float Wd = (float)w, Hd = (float)h;
    // Dim the scene (the reference's .tw-help radial scrim, approximated with a flat dark veil --
    // see drawKeyartScrim for why the GDI+ path-gradient vignette was dropped). When the sheet is
    // opened from the start screen the keyart cache has already been blitted above.
    {
        SolidBrush dim(col(172, 3, 9, 15));
        g.FillRectangle(&dim, 0.0f, 0.0f, Wd, Hd);
    }
    const float cw = std::min((float)kHelpW * u, Wd - 80.0f * u);
    const float ch = (float)kHelpH * u;
    const float cx0 = (Wd - cw) * 0.5f, cy0 = (Hd - ch) * 0.5f;
    g_s.cardRect.left = (LONG)cx0; g_s.cardRect.top = (LONG)cy0;
    g_s.cardRect.right = (LONG)(cx0 + cw); g_s.cardRect.bottom = (LONG)(cy0 + ch);

    // card (tw-help-card tw-glass)
    fillRound(g, cx0, cy0 + 10.0f * u, cw, ch, 18.0f * u, col(90, 0, 0, 0));
    fillRound(g, cx0, cy0, cw, ch, 18.0f * u, col(242, 10, 16, 23));
    strokeRound(g, cx0 + 0.5f, cy0 + 0.5f, cw - 1.0f, ch - 1.0f, 18.0f * u, col(84, 150, 200, 222), 1.0f);
    line(g, cx0 + 22.0f * u, cy0 + 1.6f * u, cx0 + cw - 22.0f * u, cy0 + 1.6f * u, col(26, 255, 255, 255), 1.0f);

    // header
    drawTextUtf8(g, g_f.helpTitle, "控制表", cx0 + 32.0f * u, cy0 + 18.0f * u, cw - 120.0f * u,
                 36.0f * u, INK);
    drawTextUtf8(g, g_f.helpSub,
                 "点击画面抓取鼠标；Esc 依次关闭控制表 / 拍照 / 面板，再释放鼠标。Tab 与 Shift+Tab 切换设置页。",
                 cx0 + 32.0f * u, cy0 + 55.0f * u, cw - 120.0f * u, 20.0f * u, INK3);
    {
        const float bx = cx0 + cw - 32.0f * u - 30.0f * u, by = cy0 + 22.0f * u;
        g_s.closeRect.left = (LONG)bx; g_s.closeRect.top = (LONG)by;
        g_s.closeRect.right = (LONG)(bx + 30.0f * u); g_s.closeRect.bottom = (LONG)(by + 30.0f * u);
        if (g_s.hoverClose) fillRound(g, bx, by, 30.0f * u, 30.0f * u, 9.0f * u, col(70, 40, 54, 66));
        const Color xc = g_s.hoverClose ? INK : INK3;
        const float mx = bx + 15.0f * u, my = by + 15.0f * u;
        Pen xp(xc, 1.8f * u);
        xp.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawLine(&xp, (REAL)(mx - 6.0f * u), (REAL)(my - 6.0f * u), (REAL)(mx + 6.0f * u), (REAL)(my + 6.0f * u));
        g.DrawLine(&xp, (REAL)(mx + 6.0f * u), (REAL)(my - 6.0f * u), (REAL)(mx - 6.0f * u), (REAL)(my + 6.0f * u));
    }

    // three columns (ui.css .tw-help-grid: repeat(3, 1fr))
    const float gap = 26.0f * u;
    const float colW = (cw - 64.0f * u - 2.0f * gap) / 3.0f;
    const struct { const char* title; const HelpRow* rows; int n; } cols[3] = {
        { "移动", kHelpMove, (int)(sizeof(kHelpMove) / sizeof(kHelpMove[0])) },
        { "交互", kHelpInteract, (int)(sizeof(kHelpInteract) / sizeof(kHelpInteract[0])) },
        { "界面", kHelpUi, (int)(sizeof(kHelpUi) / sizeof(kHelpUi[0])) },
    };
    const float top = cy0 + 96.0f * u;
    const float rowH = 38.0f * u;
    for (int c = 0; c < 3; ++c)
    {
        const float x = cx0 + 32.0f * u + (colW + gap) * (float)c;
        drawSpaced(g, g_f.helpCol, cols[c].title, x, top, 20.0f * u, 2.6f, AQUA, 0);
        line(g, x, top + 25.0f * u, x + colW, top + 25.0f * u, col(70, 95, 135, 150), 1.0f);
        for (int r = 0; r < cols[c].n; ++r)
        {
            const HelpRow& row = cols[c].rows[r];
            const float ry = top + 32.0f * u + rowH * (float)r;
            line(g, x, ry, x + colW, ry, col(26, 78, 108, 122), 1.0f);
            const float cyRow = ry + rowH * 0.52f;
            const float kw = drawKbds(g, row.keys, row.nkeys, x, cyRow, u, INK);
            const float tx = x + std::max(64.0f * u, kw + 10.0f * u);
            drawTextUtf8(g, g_f.helpRow, row.text, tx, ry + 6.0f * u, x + colW - tx, rowH - 10.0f * u,
                         INK2);
        }
    }

    // footer (ui.css .tw-help-guide / .tw-panel-foot): a one-line what-to-do plus the close hint.
    {
        const float fy = cy0 + ch - 56.0f * u;
        line(g, cx0 + 32.0f * u, fy, cx0 + cw - 32.0f * u, fy, col(44, 80, 112, 126), 1.0f);
        drawTextUtf8(g, g_f.helpSmall,
                     "TIDEWATER  ·  沿沙滩漫步，浅滩游弋，驾船出海探索海湾。",
                     cx0 + 32.0f * u, fy + 10.0f * u, cw - 200.0f * u, 22.0f * u, INK3);
        drawTextUtf8(g, g_f.helpSmall, "F1 / Esc 关闭", cx0 + cw - 32.0f * u - 140.0f * u,
                     fy + 10.0f * u, 140.0f * u, 22.0f * u, col(205, 175, 193, 202), StringAlignmentFar);
    }
}

// ---------------------------------------------------------------------------- overlay paint
static void paintAll(Graphics& g, int w, int h)
{
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetCompositingQuality(CompositingQualityHighQuality);
    g.SetCompositingMode(CompositingModeSourceOver);

    if (g_s.helpVisible)
    {
        if (g_s.startVisible) paintStart(g, w, h);
        paintHelp(g, w, h);
    }
    else if (g_s.startVisible) paintStart(g, w, h);
    else if (g_s.photo) paintPhoto(g, w, h);
    else
    {
        // Wave 14 (ux5): full HUD vs fps/CPU pill only vs nothing (panel toggles, see hudMode()).
        const int hm = hudMode();
        if (hm == 2) paintHud(g, w, h);
        else if (hm == 1) paintFpsPill(g, w, h);
    }
}

static void paintOverlayNow()
{
    if (!g_s.hwnd || !g_s.tgtVisible || g_s.tgtW <= 0 || g_s.tgtH <= 0) return;
    const double t0 = qpcMs();
    if (!ensureBuf(g_s.buf, g_s.tgtW, g_s.tgtH)) return;
    clearBuf(g_s.buf);
    {
        Bitmap bmp(g_s.buf.w, g_s.buf.h, g_s.buf.w * 4, PixelFormat32bppARGB, (BYTE*)g_s.buf.bits);
        Graphics g(&bmp);
        paintAll(g, g_s.buf.w, g_s.buf.h);
        g.Flush(FlushIntentionSync);
    }
    const int sx = g_s.clientX + g_s.tgtOffX;
    const int sy = g_s.clientY + g_s.tgtOffY;
    present(g_s.buf, g_s.hwnd, sx, sy);
    if (!g_s.shown)
    {
        ShowWindow(g_s.hwnd, SW_SHOWNOACTIVATE);
        g_s.shown = true;
    }
    const double paintMs = qpcMs() - t0;
    g_s.paintMsSum += paintMs;
    ++g_s.paintCount;
    if (std::getenv("TW_SHELL_LOG") && hudMode() == 0)
        OSG_NOTICE << "[Tidewater] shell: overlay paint " << paintMs << " ms (" << g_s.tgtW << "x"
                   << g_s.tgtH << ")" << std::endl;
    g_s.offX = g_s.tgtOffX; g_s.offY = g_s.tgtOffY;
    g_s.bufW = g_s.buf.w; g_s.bufH = g_s.buf.h;
    g_s.dirty = false;
}

// ---------------------------------------------------------------------------- splash
static void paintSplash(Graphics& g, int w, int h)
{
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetCompositingQuality(CompositingQualityHighQuality);
    g.SetCompositingMode(CompositingModeSourceOver);

    const float u = g_s.scale;
    const float Wd = (float)w, Hd = (float)h;
    // Backdrop cached once; the stage/status/progress updates (twTick -> splashStatus) then only
    // redraw the text + bar over a fast blit instead of rescaling the keyart on every stage.
    if (!g_sp.bg || g_sp.bgW != w || g_sp.bgH != h)
    {
        delete g_sp.bg;
        g_sp.bg = new Bitmap(w, h, PixelFormat32bppARGB);
        Graphics cg(g_sp.bg);
        cg.SetSmoothingMode(SmoothingModeAntiAlias);
        cg.SetPixelOffsetMode(PixelOffsetModeHalf);
        cg.SetCompositingQuality(CompositingQualityHighQuality);
        cg.SetCompositingMode(CompositingModeSourceOver);
        cg.Clear(col(0, 0, 0, 0));
        drawKeyart(cg, w, h);
        drawKeyartScrim(cg, w, h);
        cg.Flush(FlushIntentionSync);
        g_sp.bgW = w;
        g_sp.bgH = h;
    }
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.DrawImage(g_sp.bg, RectF(0.0f, 0.0f, (float)w, (float)h), 0, 0, (float)w, (float)h, UnitPixel);
    g.SetInterpolationMode(InterpolationModeDefault);

    const float left = std::max(40.0f * u, std::min(112.0f * u, Wd * 0.06f));
    const float bottom = std::max(24.0f * u, std::min(96.0f * u, Hd * 0.07f));
    const float baseY = Hd - bottom;

    drawSpaced(g, g_f.splashKicker, "AN ISLAND FISHING GAME", left, baseY - 300.0f * u, 22.0f * u,
               4.5f, SUN, 0, true);
    drawSpaced(g, g_f.splashTitle, "TIDEWATER", left, baseY - 274.0f * u, 150.0f * u, 30.0f,
               col(255, 251, 244, 232), 0, true);
    drawTextShadow(g, g_f.splashTag, W("潮起潮落，驾船出海，在礁石与深水之间漫游。"),
                   left, baseY - 128.0f * u, 960.0f * u, 26.0f * u, col(235, 226, 238, 244),
                   StringAlignmentNear, 0.0f, 2.0f * u, 160);

    // progress panel (ui.css .loader-panel): status + percent, bar, note.
    drawTextShadow(g, g_f.splashStatus, W(g_sp.status.empty() ? "Building world…" : g_sp.status.c_str()),
                   left, baseY - 92.0f * u, 700.0f * u, 26.0f * u, INK, StringAlignmentNear,
                   0.0f, 1.0f * u, 140);
    {
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", (int)(std::min(1.0f, std::max(0.0f, g_sp.progress)) * 100.0f + 0.5f));
        drawTextUtf8(g, g_f.clock, pct, left + 560.0f * u, baseY - 92.0f * u, 80.0f * u,
                     26.0f * u, INK2, StringAlignmentFar);
    }
    {
        const float barW = 640.0f * u, barH = 4.0f * u, by = baseY - 58.0f * u;
        fillRound(g, left, by, barW, barH, barH * 0.5f, col(72, 255, 255, 255));
        const float fw = std::max(4.0f * u, barW * std::min(1.0f, std::max(0.0f, g_sp.progress)));
        LinearGradientBrush br(RectF(left, by, fw, barH), col(255, 255, 218, 168), AQUA,
                               LinearGradientModeHorizontal);
        g.FillRectangle(&br, left, by, fw, barH);
    }
    drawTextShadow(g, g_f.splashSmall,
                   W("首次启动会编译着色器并生成岛屿缓存；之后的启动会快很多。"),
                   left, baseY - 40.0f * u, 900.0f * u, 22.0f * u, col(220, 170, 188, 198),
                   StringAlignmentNear, 0.0f, 1.0f * u, 140);

    drawSpaced(g, g_f.version, "TIDEWATER · M2", Wd - 48.0f * u, 32.0f * u, 20.0f * u, 2.6f,
               col(190, 206, 220, 228), 2);
}

static void paintSplashNow()
{
    if (!g_sp.hwnd || g_sp.w <= 0 || g_sp.h <= 0) return;
    const double t0 = qpcMs();
    if (!ensureBuf(g_sp.buf, g_sp.w, g_sp.h)) return;
    clearBuf(g_sp.buf);
    {
        Bitmap bmp(g_sp.buf.w, g_sp.buf.h, g_sp.buf.w * 4, PixelFormat32bppARGB, (BYTE*)g_sp.buf.bits);
        Graphics g(&bmp);
        paintSplash(g, g_sp.buf.w, g_sp.buf.h);
        g.Flush(FlushIntentionSync);
    }
    present(g_sp.buf, g_sp.hwnd, 0, 0);
    g_sp.lastPaint = qpcMs();
    if (std::getenv("TW_SHELL_LOG"))
        OSG_NOTICE << "[Tidewater] shell: splash paint " << (g_sp.lastPaint - t0) << " ms ("
                   << g_sp.w << "x" << g_sp.h << ") status=" << g_sp.status << std::endl;
}

// The splash is the loader: shown while the world is generated, BEFORE the GL window exists. It
// is a borderless full-screen topmost layer, click-through and never activated. If anything about
// it fails it simply does not appear -- the start overlay still covers the gap after the first
// frame, so this is a pure improvement, never a dependency.
static void splashStart(const char* assetDir, bool isShot, bool bakeOnly)
{
    if (isShot || bakeOnly) return;
    if (const char* se = std::getenv("TW_SHELL")) if (se[0] == '0') return;
    if (const char* st = std::getenv("TW_START")) if (st[0] == '0') return;
    if (const char* sp = std::getenv("TW_SPLASH")) if (sp[0] == '0') return;
    if (std::getenv("TW_PANELSHOT")) return;      // offscreen panel evidence: no desktop window
    if (g_sp.active) return;
    // GDI+ must be up before any GDI+ object (FontFamily/Image) is constructed; the panel normally
    // starts it later, but the splash runs before the panel is built.
    if (!tw_tune::g_gdiToken)
    {
        GdiplusStartupInput gi;
        if (GdiplusStartup(&tw_tune::g_gdiToken, &gi, 0) != Ok) return;
    }
    g_s.scale = dpiScale();
    ensureFonts();
    ensureKeyart(assetDir ? assetDir : "");
    g_sp.assetDir = assetDir ? assetDir : "";
    g_sp.w = GetSystemMetrics(SM_CXSCREEN);
    g_sp.h = GetSystemMetrics(SM_CYSCREEN);
    if (g_sp.w < 320 || g_sp.h < 200) return;

    static bool clsReg = false;
    if (!clsReg)
    {
        WNDCLASSA wc = { 0 };
        wc.lpfnWndProc = overlayProc;
        wc.hInstance = GetModuleHandle(0);
        wc.hCursor = LoadCursor(0, IDC_ARROW);
        wc.lpszClassName = "TwShellOverlayM2";
        RegisterClassA(&wc);
        clsReg = true;
    }
    // Title must NOT be "Tidewater": FindWindowA(0, "Tidewater") is how the panel and the overlay
    // locate the GAME window, and this splash exists before the game window is realised. A second
    // "Tidewater" title would make both attach to (or get owned by) the splash, which is destroyed
    // when the real window takes over.
    g_sp.hwnd = CreateWindowExA(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE
                                    | WS_EX_TRANSPARENT,
                                "TwShellOverlayM2", "Tidewater Loader", WS_POPUP,
                                0, 0, g_sp.w, g_sp.h, 0, 0, GetModuleHandle(0), 0);
    if (!g_sp.hwnd) return;
    g_sp.active = true;
    g_sp.status = "Building world…";
    g_sp.progress = 0.04f;
    paintSplashNow();
    ShowWindow(g_sp.hwnd, SW_SHOWNOACTIVATE);
    OSG_NOTICE << "[Tidewater] shell: splash shown (keyart + Building world, " << g_sp.w << "x"
               << g_sp.h << ")" << std::endl;
}

static void splashStatus(const char* what)
{
    if (!g_sp.active || !g_sp.hwnd || !what) return;
    const std::string s(what);
    g_sp.status = s;
    float p = g_sp.progress + 0.08f;
    if (s.find("terrain") != std::string::npos) p = 0.42f;
    else if (s.find("scene assembly") != std::string::npos) p = 0.82f;
    else if (s.find("viewer realise") != std::string::npos) p = 0.93f;
    else if (s.find("post-processing") != std::string::npos) p = 0.97f;
    g_sp.progress = std::min(0.98f, std::max(g_sp.progress, p));
    // Repainting a full-screen layered window is the expensive part of the loader, and the last
    // two startup stages arrive within ~150 ms of each other; keep the status text current but
    // only redraw when the previous stage has been on screen for a moment.
    if (qpcMs() - g_sp.lastPaint < 650.0) return;
    paintSplashNow();
}

static void splashEnd()
{
    if (g_sp.hwnd)
    {
        DestroyWindow(g_sp.hwnd);
        g_sp.hwnd = 0;
    }
    if (g_sp.active)
    {
        OSG_NOTICE << "[Tidewater] shell: splash hidden" << std::endl;
        g_sp.active = false;
    }
    delete g_sp.bg;
    g_sp.bg = 0;
    g_sp.bgW = g_sp.bgH = 0;
    freeBuf(g_sp.buf);
}

// ---------------------------------------------------------------------------- window
static void ensureKeyart(const std::string& assetDir)
{
    if (g_keyartTried) return;
    g_keyartTried = true;
    std::string path = assetDir;
    if (!path.empty() && path.back() != '/') path += "/";
    path += "ui/keyart.jpg";
    std::wstring wp = W(path.c_str());
    Image* img = new Image(wp.c_str());
    if (img->GetLastStatus() == Ok && img->GetWidth() > 0)
    {
        g_keyart = img;
        OSG_NOTICE << "[Tidewater] shell: keyart loaded " << img->GetWidth() << "x"
                   << img->GetHeight() << " (" << path << ")" << std::endl;
    }
    else
    {
        delete img;
        OSG_NOTICE << "[Tidewater] shell: keyart unavailable (" << path
                   << "), using gradient fallback (run tools/assets/ui_keyart.mjs)" << std::endl;
    }
}

// Forward declaration: overlayProc is defined after the state helpers it calls.
static LRESULT CALLBACK overlayProc(HWND h, UINT m, WPARAM w, LPARAM l);

static void ensureWindowClass()
{
    static bool done = false;
    if (done) return;
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = overlayProc;
    wc.hInstance = GetModuleHandle(0);
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.lpszClassName = "TwShellOverlayM2";
    RegisterClassA(&wc);
    done = true;
}

static void setClickThrough(bool on)
{
    if (!g_s.hwnd || g_s.clickThrough == on) return;
    g_s.clickThrough = on;
    LONG_PTR ex = GetWindowLongPtrA(g_s.hwnd, GWL_EXSTYLE);
    if (on) ex |= WS_EX_TRANSPARENT;
    else    ex &= ~(LONG_PTR)WS_EX_TRANSPARENT;
    SetWindowLongPtrA(g_s.hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(g_s.hwnd, 0, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

static void layoutTarget()
{
    const float u = g_s.scale;
    bool vis = false;
    int ox = 0, oy = 0, w = 0, h = 0;
    if (g_s.clientW > 0 && g_s.clientH > 0)
    {
        if (g_s.helpVisible || g_s.startVisible)
        {
            ox = 0; oy = 0; w = g_s.clientW; h = g_s.clientH; vis = true;
        }
        else if (g_s.photo)
        {
            w = (int)(kPhotoW * u + 0.5f);
            h = (int)(kPhotoH * u + 0.5f);
            ox = (g_s.clientW - w) / 2;
            oy = g_s.clientH - (int)(kPhotoBottom * u + 0.5f) - h;
            vis = true;
        }
        else
        {
            const int hm = hudMode();
            if (hm == 2 || hm == 1)
            {
                w = (int)((hm == 2 ? kHudW : kFpsW) * u + 0.5f);
                h = (int)((hm == 2 ? (tw_tune::g_v.showFps ? kHudH : kHudHNoFps) : kFpsH) * u
                          + 0.5f);
                ox = (int)(kHudX * u + 0.5f);
                oy = (int)(kHudY * u + 0.5f);
                if (ox + w > g_s.clientW) ox = std::max(0, g_s.clientW - w);
                if (oy + h > g_s.clientH) oy = std::max(0, g_s.clientH - h);
                vis = true;
            }
        }
    }
    if (vis != g_s.tgtVisible || ox != g_s.tgtOffX || oy != g_s.tgtOffY || w != g_s.tgtW || h != g_s.tgtH)
    {
        g_s.tgtVisible = vis;
        g_s.tgtOffX = ox; g_s.tgtOffY = oy; g_s.tgtW = w; g_s.tgtH = h;
        g_s.dirty = true;
    }
    // HUD-only and photo hint are click-through; start and the controls sheet take the mouse.
    setClickThrough(!(g_s.startVisible || g_s.helpVisible));
}

static LRESULT CALLBACK overlayProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (h != g_s.hwnd) return DefWindowProcA(h, m, w, l);
    switch (m)
    {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursor(0, IDC_HAND)); return TRUE; }
        break;
    case WM_MOUSEMOVE:
    {
        if (g_s.helpVisible)
        {
            const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
            const bool hot = x >= g_s.closeRect.left && x < g_s.closeRect.right
                          && y >= g_s.closeRect.top && y < g_s.closeRect.bottom;
            if (hot != g_s.hoverClose) { g_s.hoverClose = hot; g_s.dirty = true; }
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    {
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (g_s.game) SetForegroundWindow(g_s.game);
        if (g_s.helpVisible)
        {
            const bool inCard = x >= g_s.cardRect.left && x < g_s.cardRect.right
                             && y >= g_s.cardRect.top && y < g_s.cardRect.bottom;
            const bool inClose = x >= g_s.closeRect.left && x < g_s.closeRect.right
                              && y >= g_s.closeRect.top && y < g_s.closeRect.bottom;
            if (inClose || !inCard) closeHelp(inClose ? "click X" : "click outside");
            return 0;
        }
        if (g_s.startVisible) { startGame("click"); return 0; }
        return 0;
    }
    case WM_CLOSE:
        return 0;                   // the overlay is never the app's close button
    }
    return DefWindowProcA(h, m, w, l);
}

static void init(bool isShot)
{
    // The audio tab's two-way mixer sync is useful even with the shell disabled (panel-only runs
    // and TW_PANELACT audio tests), so register it before the TW_SHELL=0 early return.
    tw_tune::cbAudioSync = &tw_tune::syncAudioUi;
    g_s.shotMode = isShot;
    g_s.interactive = !isShot;

    const char* shellEnv = std::getenv("TW_SHELL");
    const bool enabled = !(shellEnv && shellEnv[0] == '0');
    if (!enabled)
    {
        OSG_NOTICE << "[Tidewater] shell: disabled (TW_SHELL=0)" << std::endl;
        splashEnd();
        return;
    }
    auto env1 = [](const char* n) { const char* e = std::getenv(n); return e && e[0] == '1'; };
    auto flag = [](const char* n, bool def)
    {
        const char* e = std::getenv(n);
        if (!e || !e[0]) return def;
        return e[0] != '0';
    };
    if (isShot)
    {
        // --shot never gets a shell unless explicitly allowed; when allowed, the individual
        // TW_START / TW_F1 / TW_PHOTO / TW_HUD switches choose the screen to capture.
        const bool allowed = env1("TW_SHELL_SHOT") || env1("TW_START") || env1("TW_F1")
                          || env1("TW_PHOTO") || env1("TW_HUD");
        if (!allowed)
        {
            OSG_NOTICE << "[Tidewater] shell: off in shot mode (set TW_SHELL_SHOT=1 or TW_START/TW_F1/TW_PHOTO/TW_HUD=1 to include it)" << std::endl;
            splashEnd();
            return;
        }
        g_s.startVisible = flag("TW_START", false);
        g_s.helpVisible = env1("TW_F1");
        g_s.photo = env1("TW_PHOTO");
        const char* he = std::getenv("TW_HUD");
        g_s.hud = he ? (he[0] != '0') : (!g_s.startVisible && !g_s.helpVisible && !g_s.photo);
        if (g_s.photo) { g_s.helpVisible = false; }
    }
    else
    {
        const bool f1 = env1("TW_F1");
        const bool ph = env1("TW_PHOTO");
        const bool startExplicit = std::getenv("TW_START") != nullptr;
        g_s.startVisible = startExplicit ? flag("TW_START", true) : !(f1 || ph);
        g_s.helpVisible = f1;
        g_s.photo = ph;
        g_s.hud = flag("TW_HUD", true);
    }

    if (!tw_tune::g_gdiToken)
    {
        GdiplusStartupInput gi;
        if (GdiplusStartup(&tw_tune::g_gdiToken, &gi, 0) != Ok)
        {
            OSG_NOTICE << "[Tidewater] shell: GDI+ startup failed; overlay disabled" << std::endl;
            splashEnd();
            return;
        }
    }
    g_s.scale = dpiScale();
    ensureFonts();
    {
        const char* ae = std::getenv("TW_ASSET_DIR");
        ensureKeyart(ae && ae[0] ? std::string(ae) : g_assetDir);
    }

    HWND game = FindWindowA(0, "Tidewater");
    if (!game)
    {
        OSG_NOTICE << "[Tidewater] shell: game window not found; overlay disabled" << std::endl;
        splashEnd();
        return;
    }
    ensureWindowClass();
    RECT cr = { 0, 0, 0, 0 };
    POINT pt = { 0, 0 };
    GetClientRect(game, &cr);
    ClientToScreen(game, &pt);
    g_s.game = game;
    g_s.clientW = cr.right - cr.left;
    g_s.clientH = cr.bottom - cr.top;
    g_s.clientX = pt.x;
    g_s.clientY = pt.y;

    // Owned popup of the game window: above the owner, in the owner's z-order group, follows it
    // on the taskbar / when minimised; no WS_EX_TOPMOST so it never floats over other apps.
    g_s.clickThrough = true;
    g_s.shown = false;
    g_s.hwnd = CreateWindowExA(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                               "TwShellOverlayM2", "Tidewater Overlay", WS_POPUP,
                               pt.x, pt.y, std::max(1, g_s.clientW), std::max(1, g_s.clientH),
                               game, 0, GetModuleHandle(0), 0);
    if (!g_s.hwnd)
    {
        OSG_NOTICE << "[Tidewater] shell: overlay window could not be created; shell disabled" << std::endl;
        splashEnd();
        return;
    }
    g_s.enabled = true;
    g_s.dirty = true;
    OSG_NOTICE << "[Tidewater] shell: overlay hwnd " << (void*)g_s.hwnd << " owned by game "
               << (void*)game << " (" << g_s.clientW << "x" << g_s.clientH << ", scale "
               << g_s.scale << "), keyart=" << (g_keyart ? "loaded" : "fallback") << std::endl;
    // Braces matter: OSG_NOTICE expands to an `if`, so an unbraced `if ... OSG_NOTICE ...; else`
    // would bind the else to the macro's own if and never print the skipped branch.
    if (g_s.startVisible)
    {
        OSG_NOTICE << "[Tidewater] shell: start overlay visible (keyart, Enter/Space/click to start)"
                   << std::endl;
    }
    else
    {
        OSG_NOTICE << "[Tidewater] shell: start overlay skipped (TW_START=0); HUD="
                   << (g_s.hud ? "on" : "off") << (g_s.helpVisible ? ", controls shown" : "")
                   << (g_s.photo ? ", photo mode" : "") << std::endl;
    }

    // Paint the first overlay frame while the splash is still up, then drop the splash: the handoff
    // from "Building world…" to the keyart start screen (or the HUD) has no black gap, and the
    // expensive first full-screen paint happens behind the loader instead of after it.
    layoutTarget();
    if (g_s.tgtVisible) paintOverlayNow();
    g_s.lastHudPaint = (double)GetTickCount64() * 0.001;
    splashEnd();
}

static void frame(int frame)
{
    g_s.frame = frame;
    if (!g_s.enabled || !g_s.hwnd) return;

    // overlay window messages (start click, help close, hover)
    {
        MSG msg;
        while (PeekMessageA(&msg, g_s.hwnd, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    // follow the game window's client rect (move / resize / DPI)
    if (g_s.game && IsWindow(g_s.game))
    {
        RECT cr;
        POINT pt = { 0, 0 };
        if (GetClientRect(g_s.game, &cr) && ClientToScreen(g_s.game, &pt))
        {
            const int nw = cr.right - cr.left, nh = cr.bottom - cr.top;
            if (nw != g_s.clientW || nh != g_s.clientH)
            {
                g_s.clientW = nw;
                g_s.clientH = nh;
                g_s.dirty = true;
            }
            if (pt.x != g_s.clientX || pt.y != g_s.clientY)
            {
                g_s.clientX = pt.x;
                g_s.clientY = pt.y;
                g_s.dirty = true;       // re-present premultiplies, so a move re-renders
            }
        }
    }
    layoutTarget();

    // M2 N8: repaint immediately when the player interaction prompt changes (E board/helm/ashore),
    // instead of waiting for the next 5 Hz HUD tick.
    {
        static char lastPrompt[48] = { 0 };
        const char* pr = twPlayer::g_s.prompt;
        if (std::strcmp(pr, lastPrompt) != 0)
        {
            std::snprintf(lastPrompt, sizeof(lastPrompt), "%s", pr);
            g_s.dirty = true;
        }
    }

    // HUD refresh: 5 Hz is plenty for FPS/clock and keeps the 326x122 layered update off the
    // frame budget (the full-screen keyart/help is only rendered on state/size changes).
    if (g_s.tgtVisible && hudMode() != 0)
    {
        const double now = (double)GetTickCount64() * 0.001;
        if (now - g_s.lastHudPaint > 0.20)
        {
            g_s.lastHudPaint = now;
            g_s.dirty = true;
        }
        if (std::getenv("TW_SHELL_LOG") && now - g_s.lastHudLog > 2.0)
        {
            g_s.lastHudLog = now;
            const double avgPaint = g_s.paintCount > 0 ? g_s.paintMsSum / g_s.paintCount : 0.0;
            OSG_NOTICE << "[Tidewater] shell hud: fps=" << g_fps << " cpu=" << g_cpuMs
                       << "ms mode=" << modeName() << " tod=" << tw_tune::g_v.timeOfDay
                       << "h paused=" << (tw_tune::g_v.advance ? 0 : 1)
                       << " muted=" << (tw_audio::isMuted() ? 1 : 0)
                       << " overlayPaintAvg=" << avgPaint << "ms/" << g_s.paintCount
                       << " repaints" << std::endl;
            g_s.paintMsSum = 0.0;
            g_s.paintCount = 0;
        }
    }
    if (g_s.tgtVisible)
    {
        if (g_s.dirty) paintOverlayNow();
        else if (!g_s.shown)
        {
            paintOverlayNow();
            ShowWindow(g_s.hwnd, SW_SHOWNOACTIVATE);
            g_s.shown = true;
        }
    }
    else if (g_s.shown)
    {
        ShowWindow(g_s.hwnd, SW_HIDE);
        g_s.shown = false;
    }
}

static void shutdown()
{
    if (g_s.hwnd)
    {
        DestroyWindow(g_s.hwnd);
        g_s.hwnd = 0;
    }
    g_s.shown = false;
    g_s.enabled = false;
    freeBuf(g_s.buf);
    delete g_s.startBg;
    g_s.startBg = 0;
    g_s.startBgW = g_s.startBgH = 0;
    splashEnd();
    if (g_f.brand) { delete g_f.brand; g_f.brand = 0; }
}

// ---------------------------------------------------------------------------- evidence
// TW_SHELL_SHOT runs: composite the overlay buffer over the scene still the capture callback
// wrote (<prefix>_<index>.bmp) and save <prefix>.shell.png. This is the honest "what the player
// sees" for the shot-mode evidence: the GL framebuffer stays untouched (default shots are
// byte-identical), and the overlay bitmap is the same buffer UpdateLayeredWindow presents.
static void dumpShot(const char* shotPrefix, int index)
{
    if (!shotPrefix || !*shotPrefix) return;
    // Wave 16 (ux7): with HUD=0 (both panel HUD toggles off) the overlay is inactive -- tgtVisible
    // is false and g_s.buf was never allocated -- so the old guard logged "dump skipped" and the QA
    // "hud-none" evidence had no .shell.png. TW_SHELL_FORCE_DUMP=1 composites the scene still with
    // an EMPTY (fully transparent) overlay layer, which is exactly what the screen shows in that
    // state. It touches no GL pixel and is a no-op unless the env var is set.
    const bool hiddenState = !g_s.startVisible && !g_s.helpVisible && !g_s.photo && hudMode() == 0;
    const bool forceDump = std::getenv("TW_SHELL_FORCE_DUMP") != 0 && g_s.enabled && hiddenState;
    const bool active = g_s.enabled && g_s.buf.bits && g_s.bufW > 0 && g_s.bufH > 0 && g_s.tgtVisible;
    if (!active && !forceDump)
    {
        OSG_NOTICE << "[Tidewater] shell: dump skipped (overlay not active)";
        if (g_s.enabled && hiddenState)
            OSG_NOTICE << " -- HUD off; set TW_SHELL_FORCE_DUMP=1 for the empty-overlay composite";
        OSG_NOTICE << std::endl;
        return;
    }
    char scenePath[1024];
    std::snprintf(scenePath, sizeof(scenePath), "%s_%d.bmp", shotPrefix, index);
    std::wstring ws = W(scenePath);
    Bitmap scene(ws.c_str());
    if (scene.GetLastStatus() != Ok)
    {
        OSG_NOTICE << "[Tidewater] shell: dump skipped (no scene still at " << scenePath << ")"
                   << std::endl;
        return;
    }
    const int sw = (int)scene.GetWidth(), sh = (int)scene.GetHeight();
    // forceDump: a 1x1 transparent overlay (drawn as a no-op over the scene) instead of the
    // unallocated HUD buffer.
    const int bw = active ? g_s.bufW : 1, bh = active ? g_s.bufH : 1;
    const int ox = active ? g_s.offX : 0, oy = active ? g_s.offY : 0;

    // Paint the overlay a second time into an ARGB bitmap (the DIB was premultiplied for the
    // layered window; GDI+ wants plain ARGB for a clean source-over composite).
    Bitmap ov(bw, bh, PixelFormat32bppARGB);
    {
        Graphics og(&ov);
        og.Clear(col(0, 0, 0, 0));
        if (active) paintAll(og, bw, bh);
        og.Flush(FlushIntentionSync);
    }
    Bitmap out(sw, sh, PixelFormat32bppARGB);
    {
        Graphics g(&out);
        g.SetCompositingMode(CompositingModeSourceOver);
        g.SetInterpolationMode(InterpolationModeNearestNeighbor);
        g.DrawImage(&scene, 0, 0, sw, sh);
        g.DrawImage(&ov, ox, oy, bw, bh);
        g.Flush(FlushIntentionSync);
    }
    std::string base(shotPrefix);
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ".bmp") == 0)
        base = base.substr(0, base.size() - 4);
    const std::string outp = base + ".shell.png";
    CLSID png = { 0x557CF406, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E } };
    const Status st = out.Save(W(outp.c_str()).c_str(), &png, 0);
    // Also keep the bare overlay (no scene behind it) for debugging the compositing step.
    if (std::getenv("TW_SHELL_DUMP_OVERLAY"))
    {
        const std::string op = base + ".overlay.png";
        ov.Save(W(op.c_str()).c_str(), &png, 0);
        OSG_NOTICE << "[Tidewater] shell: overlay dumped " << op << std::endl;
    }
    OSG_NOTICE << "[Tidewater] shell: composite " << (st == Ok ? "saved " : "FAILED ") << outp
               << " (scene " << sw << "x" << sh << " + overlay " << bw << "x" << bh << " at "
               << ox << "," << oy << "; start=" << (g_s.startVisible ? 1 : 0)
               << " help=" << (g_s.helpVisible ? 1 : 0) << " photo=" << (g_s.photo ? 1 : 0)
               << " hud=" << (g_s.hud ? 1 : 0) << " forced=" << (forceDump ? 1 : 0) << ")"
               << std::endl;
}

} // namespace tw_shell

#else
// The demo is Windows-only (winsock + GDI panel); keep the entry points so the include stays
// harmless on other platforms.
namespace tw_shell
{
static bool onKey(int) { return false; }
static bool startVisible() { return false; }
static bool inputBlocked() { return false; }
static void init(bool) {}
static void frame(int) {}
static void dumpShot(const char*, int) {}
static void shutdown() {}
static void splashStart(const char*, bool, bool) {}
static void splashStatus(const char*) {}
static void splashEnd() {}
}
#endif // _WIN32
#endif // TW_SHELL_INC
