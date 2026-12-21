// Settings panel -- the game's own settings surface, in Chinese.
//
// The reference project drives its whole look from a lil-gui panel
// (src/ui/UI.js + ui.css): glass card, aqua accent, folder sections with chevrons,
// hairline tracks, right-aligned mono values, chips for presets. This is the same
// parameter tree drawn by hand with GDI+ -- there is no Qt SDK on this machine, so
// the widgets are painted rather than imported. The panel therefore owns its own
// hit testing: every row is a rectangle in a list rebuilt on tab switch, scroll,
// resize or folder collapse, and the mouse handlers just ask which rectangle was hit.
//
// Included from tunables.inc, inside namespace tw_tune.
#ifndef TW_PANEL_INC
#define TW_PANEL_INC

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

using namespace Gdiplus;

// ------------------------------------------------------------------ model
enum Kind { K_FOLDER, K_SECTION, K_SLIDER, K_TOGGLE, K_SELECT, K_BUTTON,
            K_INFO, K_CHIPS, K_NOTE };

struct Item
{
    Kind kind = K_SECTION;
    const char* label = "";
    float* f = 0;              // slider / toggle (value) binding
    bool*  b = 0;              // toggle binding
    float lo = 0.0f, hi = 1.0f, step = 0.0f;
    bool  logScale = false;
    int   fmt = 0;             // 0 %.2f  1 %.1f  2 int  3 percent  4 deg  5 metres x2
                               // 6 clock  7 %.3f  9 int metres
    const char* unit = "";
    int*  sel = 0;             // select binding
    const char* const* opts = 0;
    int   nopts = 0;
    void (*fn)() = 0;          // button
    void (*fnIdx)(int) = 0;    // chips
    const char* (*info)() = 0; // info row
    bool  restart = false;     // value is read at start-up: shows the 重启 tag
    float def = 0.0f;          // captured at populate() time, for the "modified" mark
    bool  defBool = false;
    int   group = -1;          // owning folder index, -1 inside a bare section
    bool  open = true;         // folder state
};

// ------------------------------------------------------------------ palette
// Matched to ui.css: --tw-glass rgba(12,18,26,.62), --tw-aqua #5fe3d4,
// --tw-ink #eef6f8, --tw-line rgba(170,215,235,.12), --tw-fill rgba(170,215,235,.07).
static const Color C_BG      (255, 12, 18, 26);
static const Color C_EDGE    (255, 44, 58, 70);
static const Color C_LINE    (255, 34, 46, 58);
static const Color C_TEXT    (255, 238, 246, 248);
static const Color C_DIM     (255, 196, 208, 214);
static const Color C_FAINT   (255, 138, 153, 163);
static const Color C_AQUA    (255,  95, 227, 212);
static const Color C_AQUA_D  (255,  40, 120, 118);
static const Color C_SUN     (255, 255, 184, 107);
static const Color C_FILL    (255,  21, 30, 39);
static const Color C_FILL2   (255,  27, 38, 49);
static const Color C_SEG     (255,  16, 23, 31);
static const Color C_TRACK   (255,  34, 47, 58);
static const Color C_THUMB   (255, 244, 251, 252);
static const Color C_WARN    (255, 255, 122, 133);

// ------------------------------------------------------------------ state
static HWND    g_win = 0;
static HDC     g_memDC = 0;
static HBITMAP g_memBmp = 0, g_oldBmp = 0;
static void*   g_bufBits = 0;
static int     g_bufW = 0, g_bufH = 0;
static float   g_scale = 1.0f;
static int     g_screenH = 0;
static bool    g_built = false;
static int     g_tab = 0;
static int     g_scroll = 0;
static int     g_contentH = 0, g_viewH = 0;
static int     g_hover = -1, g_drag = -1;
static int     g_press = -1;             // row under a held mouse button (hover/press feedback)
static int     g_hoverPart = 0;          // sub-part of the hovered row (0 body, 1 track, 2 folder pill)
static bool    g_collapsed = false;      // panel is folded into the small "画质设置 / 弹出" bar
static int     g_hotChip = -1;
static int     g_tabScroll[32] = { 0 };  // per-page scroll memory (Tab / click / hide+show)
static int     g_dragY = 0, g_dragWinX = 0, g_dragWinY = 0;
static bool    g_dragWin = false;
static ULONG_PTR g_gdiToken = 0;

static std::vector<Item> g_items;
static std::vector<int>  g_tabFirst;
static std::vector<std::wstring> g_wlabel;
static std::wstring g_wvalue[512];

static Font* g_fLabel = 0;
static Font* g_fValue = 0;
static Font* g_fSmall = 0;
static Font* g_fTitle = 0;
static Font* g_fSub   = 0;
static Font* g_fSection = 0;
static Font* g_fNav = 0;

struct Hit { RECT rc; int idx; int part; };          // part: 0 body, 1 track
static std::vector<Hit> g_hits;
struct Card { RECT rc; int folder; };                // folder background, drawn behind rows
static std::vector<Card> g_cards;

// geometry, in device pixels after g_scale
static int W()     { return (int)(560 * g_scale); }   // 474 was too tight for icon + Chinese tab names + pills
static int HDR()   { return (int)(54 * g_scale); }
static int PAD()   { return (int)(16 * g_scale); }
static int TABROW(){ return (int)(50 * g_scale); }
static int PAGEHDR(){ return (int)(38 * g_scale); }   // page title + 弹出 / 关闭 row, under the tab strip
static int FOOT()  { return (int)(34 * g_scale); }
static int W_MINI(){ return (int)(232 * g_scale); }   // collapsed bar
static int H_MINI(){ return (int)(46 * g_scale); }

static const char* const kTabLabel[] = {
    "海面", "海岸", "天空", "相机", "特效", "性能", "模拟", "调试", "音频", "显示"
};
// English subtitles for the page header only; the tab strip is Chinese.
static const char* const kTabLabelEn[] = {
    "Ocean", "Shore", "Sky", "Camera", "Effects", "Performance", "Sim", "Debug", "Audio",
    "Display"
};
static const int kTabCount = 10;   // Wave 14 (ux5): + 显示 / Display page

static std::wstring widen(const char* s)
{
    if (!s || !*s) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, 0, 0);
    std::wstring w((size_t)(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

// ------------------------------------------------------------------ value <-> slider
static float valueToPos(const Item& it)
{
    float v = *it.f;
    if (v < it.lo) v = it.lo;
    if (v > it.hi) v = it.hi;
    if (it.logScale && it.lo > 0.0f)
        return (float)(std::log(v / it.lo) / std::log(it.hi / it.lo));
    return (v - it.lo) / (it.hi - it.lo);
}

static void posToValue(Item& it, float t)
{
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float v = (it.logScale && it.lo > 0.0f)
            ? it.lo * std::pow(it.hi / it.lo, t)
            : it.lo + (it.hi - it.lo) * t;
    if (it.step > 0.0f) v = it.lo + std::floor((v - it.lo) / it.step + 0.5f) * it.step;
    if (v < it.lo) v = it.lo;
    if (v > it.hi) v = it.hi;
    *it.f = v;
    if (it.fn) it.fn();
}

static void formatValue(const Item& it, char* out, size_t n)
{
    const float v = *it.f;
    const char* u = (it.unit && it.unit[0]) ? " " : "";
    switch (it.fmt)
    {
    case 1: std::snprintf(out, n, "%.1f%s%s", v, u, it.unit); break;
    case 2: std::snprintf(out, n, "%d%s%s", (int)std::floor(v + 0.5f), u, it.unit); break;
    case 3: std::snprintf(out, n, "%d%%", (int)std::floor(v * 100.0f + 0.5f)); break;
    case 4: std::snprintf(out, n, "%d°", (int)std::floor(v + 0.5f)); break;
    case 5: std::snprintf(out, n, "%.1f m", v * 2.0f); break;
    case 6:
    {
        int mins = (int)std::floor(v * 60.0f + 0.5f);
        std::snprintf(out, n, "%02d:%02d", (mins / 60) % 24, mins % 60);
        break;
    }
    case 7: std::snprintf(out, n, "%.3f%s%s", v, u, it.unit); break;
    case 9: std::snprintf(out, n, "%d m", (int)std::floor(v + 0.5f)); break;
    case 10: std::snprintf(out, n, "%d", (int)std::floor(v + 0.5f)); break;
    case 11: std::snprintf(out, n, "%.2f×", v); break;   // sensitivity / throttle / steer
    case 12: std::snprintf(out, n, "%.1f×", v); break;   // camera ease / chase follow
    default: std::snprintf(out, n, "%.2f%s%s", v, u, it.unit); break;
    }
}

static void formatValueW(const Item& it, std::wstring& w)
{
    char b[64];
    formatValue(it, b, sizeof(b));
    w = widen(b);
}

// ------------------------------------------------------------------ drawing helpers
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

static void fillRound(Graphics& g, RectF rc, float r, const Color& c)
{
    GraphicsPath* p = roundPath(rc, r);
    SolidBrush br(c);
    g.FillPath(&br, p);
    delete p;
}

static void strokeRound(Graphics& g, RectF rc, float r, const Color& c, float w)
{
    GraphicsPath* p = roundPath(rc, r);
    Pen pen(c, w);
    g.DrawPath(&pen, p);
    delete p;
}

static void fillRoundV(Graphics& g, RectF rc, float r, const Color& top, const Color& bot)
{
    GraphicsPath* p = roundPath(rc, r);
    LinearGradientBrush br(rc, top, bot, LinearGradientModeVertical);
    g.FillPath(&br, p);
    delete p;
}

static void fillRoundH(Graphics& g, RectF rc, float r, const Color& left, const Color& right)
{
    GraphicsPath* p = roundPath(rc, r);
    LinearGradientBrush br(rc, left, right, LinearGradientModeHorizontal);
    g.FillPath(&br, p);
    delete p;
}

static void drawText(Graphics& g, Font* f, const std::wstring& s, RectF rc, const Color& c,
                     StringAlignment ha = StringAlignmentNear)
{
    SolidBrush br(c);
    StringFormat sf;
    sf.SetAlignment(ha);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(s.c_str(), -1, f, rc, &sf, &br);
}

// Minimal line icons: one glyph per tab, drawn rather than loaded so the panel has no assets.
static void drawIcon(Graphics& g, int id, RectF r, const Color& col)
{
    Pen pen(col, 1.5f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    pen.SetLineJoin(LineJoinRound);
    const float s = std::min(r.Width, r.Height);
    const float cx = r.X + r.Width * 0.5f, cy = r.Y + r.Height * 0.5f;
    switch (id)
    {
    case 0: // ocean: two swells
        for (int k = 0; k < 2; ++k)
        {
            GraphicsPath p;
            const float y = cy - s * 0.16f + k * s * 0.32f;
            p.AddBezier(r.X, y, r.X + s * 0.26f, y - s * 0.24f, r.X + s * 0.40f, y + s * 0.24f, cx, y);
            p.AddBezier(cx, y, r.X + s * 0.72f, y - s * 0.24f, r.X + s * 0.86f, y + s * 0.24f, r.X + s, y);
            g.DrawPath(&pen, &p);
        }
        break;
    case 1: // shore: a breaking curl over the beach line
    {
        GraphicsPath p;
        p.AddBezier(r.X + s * 0.10f, cy + s * 0.06f, r.X + s * 0.10f, cy - s * 0.40f,
                    r.X + s * 0.64f, cy - s * 0.48f, r.X + s * 0.68f, cy - s * 0.04f);
        p.AddBezier(r.X + s * 0.68f, cy - s * 0.04f, r.X + s * 0.72f, cy + s * 0.18f,
                    r.X + s * 0.50f, cy + s * 0.22f, r.X + s * 0.42f, cy + s * 0.10f);
        g.DrawPath(&pen, &p);
        g.DrawLine(&pen, (REAL)(r.X + s * 0.08f), (REAL)(cy + s * 0.34f),
                   (REAL)(r.X + s * 0.92f), (REAL)(cy + s * 0.34f));
    }
    break;
    case 2: // sky: sun with rays
        g.DrawEllipse(&pen, cx - s * 0.19f, cy - s * 0.19f, s * 0.38f, s * 0.38f);
        for (int k = 0; k < 4; ++k)
        {
            const double a = k * 3.14159265 / 4.0 + 0.4;
            g.DrawLine(&pen, (REAL)(cx + std::cos(a) * s * 0.29f), (REAL)(cy + std::sin(a) * s * 0.29f),
                       (REAL)(cx + std::cos(a) * s * 0.46f), (REAL)(cy + std::sin(a) * s * 0.46f));
            g.DrawLine(&pen, (REAL)(cx - std::cos(a) * s * 0.29f), (REAL)(cy - std::sin(a) * s * 0.29f),
                       (REAL)(cx - std::cos(a) * s * 0.46f), (REAL)(cy - std::sin(a) * s * 0.46f));
        }
        break;
    case 3: // camera
        strokeRound(g, RectF(r.X + s * 0.04f, cy - s * 0.20f, s * 0.92f, s * 0.44f),
                    s * 0.10f, col, 1.5f);
        g.DrawEllipse(&pen, cx - s * 0.12f, cy - s * 0.12f, s * 0.24f, s * 0.24f);
        break;
    case 4: // post: four-point sparkle
    {
        GraphicsPath p;
        p.AddLine(cx, r.Y + s * 0.06f, cx + s * 0.12f, cy);
        p.AddLine(cx + s * 0.12f, cy, cx, r.Y + s * 0.94f);
        p.AddLine(cx, r.Y + s * 0.94f, cx - s * 0.12f, cy);
        p.AddLine(cx - s * 0.12f, cy, cx, r.Y + s * 0.06f);
        g.DrawPath(&pen, &p);
        g.DrawLine(&pen, (REAL)(r.X + s * 0.04f), (REAL)cy, (REAL)(r.X + s * 0.96f), (REAL)cy);
    }
    break;
    case 5: // performance: gauge
        g.DrawArc(&pen, r.X + s * 0.08f, cy - s * 0.36f, s * 0.84f, s * 0.84f, 180.0f, 140.0f);
        g.DrawLine(&pen, (REAL)cx, (REAL)(cy + s * 0.10f), (REAL)(cx + s * 0.24f), (REAL)(cy - s * 0.12f));
        break;
    case 6: // sim: clock face
        g.DrawEllipse(&pen, cx - s * 0.40f, cy - s * 0.40f, s * 0.80f, s * 0.80f);
        g.DrawLine(&pen, (REAL)cx, (REAL)cy, (REAL)cx, (REAL)(cy - s * 0.24f));
        g.DrawLine(&pen, (REAL)cx, (REAL)cy, (REAL)(cx + s * 0.20f), (REAL)(cy + s * 0.10f));
        break;
    case 7: // debug: terminal lines with a caret
        for (int k = 0; k < 2; ++k)
        {
            const float y = cy - s * 0.18f + k * s * 0.36f;
            g.DrawLine(&pen, (REAL)(r.X + s * 0.34f), (REAL)y, (REAL)(r.X + s * 0.92f), (REAL)y);
        }
        g.DrawLine(&pen, (REAL)(r.X + s * 0.08f), (REAL)(cy - s * 0.18f),
                   (REAL)(r.X + s * 0.26f), (REAL)cy);
        g.DrawLine(&pen, (REAL)(r.X + s * 0.26f), (REAL)cy,
                   (REAL)(r.X + s * 0.08f), (REAL)(cy + s * 0.18f));
        break;
    case 8: // audio: speaker body + two sound waves
    {
        GraphicsPath p;
        p.AddLine(r.X + s * 0.10f, cy - s * 0.14f, r.X + s * 0.28f, cy - s * 0.14f);
        p.AddLine(r.X + s * 0.28f, cy - s * 0.14f, r.X + s * 0.52f, cy - s * 0.36f);
        p.AddLine(r.X + s * 0.52f, cy - s * 0.36f, r.X + s * 0.52f, cy + s * 0.36f);
        p.AddLine(r.X + s * 0.52f, cy + s * 0.36f, r.X + s * 0.28f, cy + s * 0.14f);
        p.AddLine(r.X + s * 0.28f, cy + s * 0.14f, r.X + s * 0.10f, cy + s * 0.14f);
        p.CloseFigure();
        g.DrawPath(&pen, &p);
        g.DrawArc(&pen, r.X + s * 0.34f, cy - s * 0.27f, s * 0.38f, s * 0.54f, -55.0f, 110.0f);
        g.DrawArc(&pen, r.X + s * 0.40f, cy - s * 0.42f, s * 0.58f, s * 0.84f, -48.0f, 96.0f);
    }
    break;
    case 9: // display: a monitor with a stand
        strokeRound(g, RectF(r.X + s * 0.06f, cy - s * 0.36f, s * 0.88f, s * 0.56f),
                    s * 0.10f, col, 1.5f);
        g.DrawLine(&pen, (REAL)cx, (REAL)(cy + s * 0.20f), (REAL)cx, (REAL)(cy + s * 0.40f));
        g.DrawLine(&pen, (REAL)(cx - s * 0.24f), (REAL)(cy + s * 0.40f),
                   (REAL)(cx + s * 0.24f), (REAL)(cy + s * 0.40f));
        break;
    default:
        break;
    }
}

// Folder glyph: a rounded card with a tab, so a group header never wears the page's own icon.
static void drawFolderIcon(Graphics& g, RectF r, const Color& col)
{
    Pen pen(col, 1.4f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    const float s = std::min(r.Width, r.Height);
    RectF card(r.X + s * 0.08f, r.Y + s * 0.24f, s * 0.84f, s * 0.58f);
    strokeRound(g, card, s * 0.12f, col, 1.4f);
    g.DrawLine(&pen, (REAL)(r.X + s * 0.20f), (REAL)(r.Y + s * 0.24f),
               (REAL)(r.X + s * 0.20f), (REAL)(r.Y + s * 0.12f));
    g.DrawLine(&pen, (REAL)(r.X + s * 0.20f), (REAL)(r.Y + s * 0.12f),
               (REAL)(r.X + s * 0.52f), (REAL)(r.Y + s * 0.12f));
    g.DrawLine(&pen, (REAL)(r.X + s * 0.52f), (REAL)(r.Y + s * 0.12f),
               (REAL)(r.X + s * 0.60f), (REAL)(r.Y + s * 0.24f));
}

// ------------------------------------------------------------------ layout
static int rowHeight(Kind k)
{
    switch (k)
    {
    case K_FOLDER:  return (int)(40 * g_scale);
    case K_SECTION: return (int)(30 * g_scale);
    case K_SLIDER:  return (int)(52 * g_scale);
    case K_TOGGLE:  return (int)(42 * g_scale);
    case K_SELECT:  return (int)(78 * g_scale);
    case K_BUTTON:  return (int)(40 * g_scale);
    case K_INFO:    return (int)(30 * g_scale);
    case K_CHIPS:   return (int)(64 * g_scale);
    case K_NOTE:    return (int)(72 * g_scale);
    default:        return (int)(44 * g_scale);
    }
}

static int contentX() { return PAD(); }
static int contentW() { return W() - PAD() * 2; }

// Button rectangles shared by paint() and hitTest() so the pixels and the click targets can never
// drift apart. All coordinates are client-relative device pixels (already scaled).
static RECT headerCloseRect()          // top bar "关闭": fold the card into the mini bar
{
    RECT r;
    const int pw = (int)(46 * g_scale), ph = (int)(24 * g_scale), xi = (int)(26 * g_scale);
    r.right = W() - PAD() - xi - (int)(6 * g_scale);
    r.left = r.right - pw;
    r.top = (HDR() - ph) / 2;
    r.bottom = r.top + ph;
    return r;
}
static RECT headerXRect()              // top bar "×": same action as 关闭
{
    RECT r;
    const int b = (int)(26 * g_scale);
    r.right = W() - PAD();
    r.left = r.right - b;
    r.top = HDR() / 2 - (int)(13 * g_scale);
    r.bottom = r.top + b;
    return r;
}
static RECT pageBtnRect(int k)         // k=0 弹出 (expand all groups), k=1 关闭 (fold all groups)
{
    RECT r;
    const int pw = (int)(46 * g_scale), ph = (int)(24 * g_scale);
    r.right = W() - PAD() - (k == 1 ? 0 : (pw + (int)(6 * g_scale)));
    r.left = r.right - pw;
    r.top = HDR() + TABROW() + (PAGEHDR() - ph) / 2;
    r.bottom = r.top + ph;
    return r;
}
static RECT miniPopupRect()            // mini bar "弹出": show the full card again
{
    RECT r;
    const int pw = (int)(46 * g_scale), ph = (int)(24 * g_scale);
    r.right = W_MINI() - PAD();
    r.left = r.right - pw;
    r.top = (H_MINI() - ph) / 2;
    r.bottom = r.top + ph;
    return r;
}
static RECT folderPillRect(int rowTop, int rowBottom)   // per-folder "关闭" / "弹出", left of the chevron
{
    RECT r;
    const int pw = (int)(46 * g_scale), ph = (int)(22 * g_scale);
    r.right = contentX() + contentW() - (int)(22 * g_scale);
    r.left = r.right - pw;
    r.top = rowTop + ((rowBottom - rowTop) - ph) / 2;
    r.bottom = r.top + ph;
    return r;
}
static bool inRect(const RECT& r, int x, int y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

// Height of one page's rows, honouring the collapsed folders.
static int pageHeight(int t)
{
    if (t < 0 || t + 1 >= (int)g_tabFirst.size()) return 0;
    int h = 0;
    bool open = true;
    bool first = true;
    for (int i = g_tabFirst[t]; i < g_tabFirst[t + 1]; ++i)
    {
        if (g_items[i].kind == K_FOLDER)
        {
            if (!first) h += (int)(8 * g_scale);   // the gap layout() opens between cards
            first = false;
            open = g_items[i].open;
            h += rowHeight(K_FOLDER);
        }
        else if (open) h += rowHeight(g_items[i].kind);
    }
    return h;
}

// The panel is a card, not a fixed frame: it takes the height of the page it is showing (capped to
// the screen and to the game window it is a child of), so a short page does not leave half a window
// of empty glass below it.
static void resizeToPage()
{
    if (!g_win) return;
    if (g_collapsed)
    {
        SetWindowPos(g_win, 0, 0, 0, W_MINI(), H_MINI(),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    RECT rc;
    GetWindowRect(g_win, &rc);
    int want = HDR() + TABROW() + PAGEHDR() + pageHeight(g_tab) + FOOT() + (int)(16 * g_scale);
    int maxH = (g_screenH > 0 ? g_screenH : (int)(900 * g_scale)) - (int)(90 * g_scale);
    // A child window is clipped to the game window (960x540 is a real target): never let the card
    // run past the host's client area, or the footer / page close row would be unreachable.
    HWND host = GetParent(g_win);
    if (host)
    {
        RECT hc;
        POINT org = { 0, 0 };
        ClientToScreen(host, &org);
        if (GetClientRect(host, &hc) && hc.bottom > 0)
        {
            const int hostMax = hc.bottom - (rc.top - org.y) - (int)(8 * g_scale);
            if (hostMax < maxH) maxH = hostMax;
        }
    }
    if (maxH < (int)(300 * g_scale)) maxH = (int)(300 * g_scale);
    if (want > maxH) want = maxH;
    if (want < (int)(340 * g_scale)) want = (int)(340 * g_scale);
    if (want > maxH) want = maxH;
    // SWP_NOZORDER: HWND_TOPMOST is not valid for a child window; the old call failed silently and
    // the card kept its creation height (760 px), which clipped the footer on a 960x540 game window.
    SetWindowPos(g_win, 0, 0, 0, W(), want, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void layout()
{
    // Clamp the scroll BEFORE building the hit list: painting the rows of the previous layout
    // offset with a freshly-clamped scroll left one blank frame when the wheel ran past the end
    // (the first layout after an overscroll built its hits with the old, too-large scroll).
    {
        RECT rc0;
        GetClientRect(g_win, &rc0);
        g_viewH = rc0.bottom - HDR() - TABROW() - PAGEHDR() - FOOT() - (int)(6 * g_scale);
        const int wantH0 = pageHeight(g_tab) + (int)(10 * g_scale);
        const int maxS0 = (wantH0 > g_viewH) ? (wantH0 - g_viewH) : 0;
        if (g_scroll > maxS0) g_scroll = maxS0;
        if (g_scroll < 0) g_scroll = 0;
    }
    g_hits.clear();
    g_cards.clear();
    const int begin = g_tabFirst[g_tab];
    const int end = (g_tab + 1 < (int)g_tabFirst.size()) ? g_tabFirst[g_tab + 1]
                                                        : (int)g_items.size();
    const int top = HDR() + TABROW() + PAGEHDR() + (int)(6 * g_scale) - g_scroll;
    int y = top;
    int curFolder = -1;
    int curCardTop = 0;
    for (int i = begin; i < end; ++i)
    {
        const Item& it = g_items[i];
        if (it.kind == K_FOLDER)
        {
            // close the previous card
            if (curFolder >= 0)
            {
                Card c;
                c.folder = curFolder;
                c.rc.left = contentX() - (int)(8 * g_scale);
                c.rc.right = contentX() + contentW() + (int)(8 * g_scale);
                c.rc.top = curCardTop;
                c.rc.bottom = y + (int)(2 * g_scale);
                g_cards.push_back(c);
                y += (int)(8 * g_scale);          // gap between cards
            }
            curFolder = i;
            curCardTop = y;
            Hit h;
            h.rc.left = contentX() - (int)(8 * g_scale);
            h.rc.right = contentX() + contentW() + (int)(8 * g_scale);
            h.rc.top = y;
            h.rc.bottom = y + rowHeight(K_FOLDER);
            h.idx = i;
            h.part = 0;
            g_hits.push_back(h);
            // The per-folder 关闭/弹出 pill is its own hit (part 2); it is appended after the row hit
            // so hitTest()'s reverse scan picks the pill first. The rest of the header still toggles.
            Hit ph;
            ph.rc = folderPillRect(y, y + rowHeight(K_FOLDER));
            ph.idx = i;
            ph.part = 2;
            g_hits.push_back(ph);
            y += rowHeight(K_FOLDER);
            continue;
        }
        if (curFolder >= 0 && !g_items[curFolder].open) continue;   // collapsed: no row, no hit
        const int rh = rowHeight(it.kind);
        Hit h;
        h.rc.left = contentX() - (int)(8 * g_scale);
        h.rc.right = contentX() + contentW() + (int)(8 * g_scale);
        h.rc.top = y;
        h.rc.bottom = y + rh;
        h.idx = i;
        h.part = 0;
        g_hits.push_back(h);
        if (it.kind == K_SLIDER)
        {
            Hit t = h;
            t.part = 1;
            t.rc.top = y + (int)(24 * g_scale);
            t.rc.bottom = y + rh;
            g_hits.push_back(t);
        }
        y += rh;
    }
    if (curFolder >= 0)
    {
        Card c;
        c.folder = curFolder;
        c.rc.left = contentX() - (int)(8 * g_scale);
        c.rc.right = contentX() + contentW() + (int)(8 * g_scale);
        c.rc.top = curCardTop;
        c.rc.bottom = y + (int)(2 * g_scale);
        g_cards.push_back(c);
    }
    g_contentH = y + g_scroll + (int)(10 * g_scale)
               - (HDR() + TABROW() + PAGEHDR() + (int)(6 * g_scale));
    if (g_contentH < 0) g_contentH = 0;

    RECT rc;
    GetClientRect(g_win, &rc);
    g_viewH = rc.bottom - HDR() - TABROW() - PAGEHDR() - FOOT() - (int)(6 * g_scale);
    const int maxScroll = (g_contentH > g_viewH) ? (g_contentH - g_viewH) : 0;
    if (g_scroll > maxScroll) g_scroll = maxScroll;
    if (g_scroll < 0) g_scroll = 0;
}

static void invalidate();
static bool panelScriptClick(int id);

// Wave 14 (ux5): the panel is a WS_CHILD of the game window, so its position is in the host's
// client coordinates. The creation call computed the top-right anchor from the client width at
// that moment; fullscreen (2400x1350 -> 2560x1440) or a resolution preset (1600x900 -> 2560x1440)
// changes the client width without moving the child, which left the card 132-500 px left of the
// right edge (and clipped at the smaller sizes). apply() calls this whenever the client size
// changed, and expand/show call it before resizeToPage().
static void panelFollowHost()
{
    if (!g_win || g_dragWin) return;
    HWND host = GetParent(g_win);
    if (!host) return;
    RECT hc;
    if (!GetClientRect(host, &hc) || hc.right <= 0) return;
    RECT wrc;
    GetWindowRect(g_win, &wrc);
    POINT org = { 0, 0 };
    ClientToScreen(host, &org);
    const int cardW = g_collapsed ? W_MINI() : W();
    const int wantX = std::max(8, (int)hc.right - (int)(28 * g_scale) - cardW);
    const int wantY = (int)(24 * g_scale);
    if (wrc.left - org.x != wantX || wrc.top - org.y != wantY)
        SetWindowPos(g_win, 0, wantX, wantY, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Fold the whole card into the small bar that the top-bar 关闭 (and ×) shows. The window stays
// visible: the bar itself carries the 弹出 button, so the panel is one click away.
static void panelCollapse()
{
    if (!g_win || g_collapsed) return;
    g_collapsed = true;
    g_hover = -1; g_hoverPart = 0; g_drag = -1; g_dragWin = false;
    g_hits.clear();
    g_cards.clear();
    SetWindowPos(g_win, 0, 0, 0, W_MINI(), H_MINI(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    invalidate();
    OSG_NOTICE << "[Tidewater] settings panel collapsed to mini bar" << std::endl;
}

// Back from the mini bar (or from a photo-mode hide) to the full card, same page and scroll.
static void panelExpand()
{
    if (!g_win || !g_collapsed) return;
    g_collapsed = false;
    g_hover = -1; g_hoverPart = 0;
    panelFollowHost();
    resizeToPage();
    layout();
    invalidate();
    OSG_NOTICE << "[Tidewater] settings panel popped out" << std::endl;
}

// H key when the panel is hidden: show the full card, never the folded bar.
static void panelShowExpanded()
{
    if (!g_win) return;
    if (g_collapsed) { g_collapsed = false; g_hover = -1; g_hoverPart = 0; }
    panelFollowHost();
    ShowWindow(g_win, SW_SHOWNOACTIVATE);
    resizeToPage();
    layout();
    invalidate();
}

// Page-level 弹出 / 关闭: expand or fold every folder on the current page.
static void panelFoldAll(bool open)
{
    if (!g_win || g_tab < 0 || g_tab + 1 >= (int)g_tabFirst.size()) return;
    bool changed = false;
    for (int i = g_tabFirst[g_tab]; i < g_tabFirst[g_tab + 1]; ++i)
    {
        if (g_items[i].kind != K_FOLDER || g_items[i].open == open) continue;
        g_items[i].open = open;
        changed = true;
    }
    if (!changed) return;
    g_scroll = 0;
    if (g_tab >= 0 && g_tab < 32) g_tabScroll[g_tab] = 0;
    resizeToPage();
    layout();
    invalidate();
    OSG_NOTICE << "[Tidewater] settings panel page " << (open ? "popped out" : "closed")
               << " (all groups)" << std::endl;
}

static bool isModified(const Item& it)
{
    if (it.kind == K_SLIDER && it.f) return std::fabs(*it.f - it.def) > 1e-5f;
    if (it.kind == K_TOGGLE && it.b) return (*it.b != it.defBool);
    return false;
}

static void blitToWindow(int w, int h)
{
    HDC dc = GetDC(g_win);
    BitBlt(dc, 0, 0, w, h, g_memDC, 0, 0, SRCCOPY);
    ReleaseDC(g_win, dc);
}

// ------------------------------------------------------------------ paint
static void paint()
{
    if (!g_win) return;
    RECT crc;
    GetClientRect(g_win, &crc);
    const int w = crc.right - crc.left, h = crc.bottom - crc.top;
    if (w <= 0 || h <= 0) return;

    if (!g_memDC || g_bufW != w || g_bufH != h)
    {
        if (g_memBmp) { SelectObject(g_memDC, g_oldBmp); DeleteObject(g_memBmp); }
        if (!g_memDC) g_memDC = CreateCompatibleDC(0);
        BITMAPINFO bi = { 0 };
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0;
        g_memBmp = CreateDIBSection(g_memDC, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        g_oldBmp = (HBITMAP)SelectObject(g_memDC, g_memBmp);
        g_bufBits = bits;
        g_bufW = w; g_bufH = h;
    }

    {
        Graphics g(g_memDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetCompositingQuality(CompositingQualityHighQuality);

        // ---- glass body
        SolidBrush bg(C_BG);
        g.FillRectangle(&bg, 0, 0, w, h);

        // ---- collapsed: a small "画质设置 | 弹出" bar instead of the card. The whole bar is the
        // 弹出 target (hit id 1002); the top-bar 关闭 / × put the panel into this state.
        if (g_collapsed)
        {
            const bool hot = (g_hover == 1002);
            const RECT pr = miniPopupRect();
            {
                SolidBrush accent(C_AQUA_D);
                g.FillRectangle(&accent, 0.0f, 0.0f, 4.0f * g_scale, (float)h);
            }
            drawText(g, g_fTitle, widen("画质设置"),
                     RectF((float)PAD(), 0.0f, 96 * g_scale, (float)h), C_TEXT);
            drawText(g, g_fSub, widen("TIDEWATER"),
                     RectF((float)PAD() + 82 * g_scale, 0.0f, 68 * g_scale, (float)h), C_FAINT);
            const RectF br((REAL)pr.left, (REAL)pr.top, (REAL)(pr.right - pr.left),
                           (REAL)(pr.bottom - pr.top));
            fillRound(g, br, 8 * g_scale,
                      hot ? Color(255, 30, 66, 67) : Color(255, 24, 50, 52));
            strokeRound(g, br, 8 * g_scale, hot ? C_AQUA : Color(255, 52, 120, 116), 1.0f);
            drawText(g, g_fSmall, widen("弹出"), br, hot ? C_TEXT : C_AQUA,
                     StringAlignmentCenter);
            Pen ln(C_LINE, 1.0f);
            g.DrawLine(&ln, 0.0f, (REAL)h - 0.5f, (REAL)w, (REAL)h - 0.5f);
            blitToWindow(w, h);
            return;
        }

        // ---- header: title + subtitle + 关闭 + ×
        drawText(g, g_fTitle, widen("画质设置"),
                 RectF((float)PAD(), (float)(2 * g_scale), 200 * g_scale,
                       (float)HDR() - 4 * g_scale), C_TEXT);
        drawText(g, g_fSub, widen("TIDEWATER"),
                 RectF((float)PAD() + 78 * g_scale, (float)(4 * g_scale),
                       160 * g_scale, (float)HDR() - 8 * g_scale), C_FAINT);
        {
            const RECT cr = headerCloseRect();
            const bool hot = (g_hover == 1000);
            const RectF br((REAL)cr.left, (REAL)cr.top, (REAL)(cr.right - cr.left),
                           (REAL)(cr.bottom - cr.top));
            fillRound(g, br, 8 * g_scale, hot ? Color(255, 40, 58, 68) : C_FILL2);
            strokeRound(g, br, 8 * g_scale, hot ? C_AQUA_D : C_LINE, 1.0f);
            drawText(g, g_fSmall, widen("关闭"), br, hot ? C_TEXT : C_DIM,
                     StringAlignmentCenter);
        }
        {
            const RECT xr = headerXRect();
            const bool hot = (g_hover == 1001);
            const RectF br((REAL)xr.left, (REAL)xr.top, (REAL)(xr.right - xr.left),
                           (REAL)(xr.bottom - xr.top));
            if (hot) fillRound(g, br, 8 * g_scale, Color(255, 30, 38, 48));
            const Color cc = hot ? C_TEXT : C_FAINT;
            Pen p(cc, 1.4f);
            p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            const float bx = br.X, cy = br.Y + br.Height * 0.5f;
            g.DrawLine(&p, (REAL)(bx + 8 * g_scale), (REAL)(cy - 5 * g_scale),
                       (REAL)(bx + 18 * g_scale), (REAL)(cy + 5 * g_scale));
            g.DrawLine(&p, (REAL)(bx + 18 * g_scale), (REAL)(cy - 5 * g_scale),
                       (REAL)(bx + 8 * g_scale), (REAL)(cy + 5 * g_scale));
        }
        Pen hdr(C_LINE, 1.0f);
        g.DrawLine(&hdr, (REAL)PAD(), (REAL)(HDR() - 0.5f), (REAL)(w - PAD()), (REAL)(HDR() - 0.5f));

        // ---- tab strip: dark well, active pill in aqua glass; every tab shows icon + Chinese name
        {
            const float tx = (float)PAD() - 4 * g_scale;
            const float tw = (float)contentW() + 8 * g_scale;
            const float ty = (float)HDR() + 4 * g_scale;
            const float th = (float)TABROW() - 8 * g_scale;
            fillRound(g, RectF(tx, ty, tw, th), 12 * g_scale, C_SEG);
            strokeRound(g, RectF(tx + 0.5f, ty + 0.5f, tw - 1.0f, th - 1.0f), 12 * g_scale,
                        C_LINE, 1.0f);
            const int n = kTabCount;
            const float gap = 2 * g_scale;
            const float inner = tw - 8 * g_scale;
            const float actW = 78 * g_scale;
            const float inW = (inner - gap * (n - 1) - actW) / (float)(n - 1);
            float x = tx + 4 * g_scale;
            for (int t = 0; t < n; ++t)
            {
                const bool active = (t == g_tab);
                const bool hot = (g_hover == 2000 + t);
                const float iw = active ? actW : inW;
                RectF ir(x, ty + 4 * g_scale, iw, th - 8 * g_scale);
                if (active)
                {
                    fillRoundV(g, ir, 9 * g_scale, Color(255, 30, 66, 67), Color(255, 20, 45, 48));
                    strokeRound(g, ir, 9 * g_scale, Color(255, 74, 158, 152), 1.0f);
                }
                else if (hot) fillRound(g, ir, 9 * g_scale, Color(255, 38, 51, 63));
                const Color ic = active ? C_AQUA : (hot ? C_TEXT : C_FAINT);
                const float iconS = (active ? 13.0f : 11.0f) * g_scale;
                const std::wstring lbl = widen(kTabLabel[t]);
                // 10 tabs in 536 px: the inactive slots are 48 px wide. 12.5 px CJK glyphs do not
                // fit there (2 chars + icon + gaps > 48), which GDI+ trimmed to "海..." — use the
                // 10.5 px font for inactive tabs so every label shows its full two characters; the
                // active tab keeps the 12.5 px font in its 78 px pill.
                const float textW = (float)lbl.size() * (active ? 12.5f : 10.5f) * g_scale;
                if (active)
                {
                    drawIcon(g, t, RectF(x + 9 * g_scale, ir.Y + (ir.Height - iconS) * 0.5f,
                                         iconS, iconS), ic);
                    drawText(g, g_fNav, lbl,
                             RectF(x + 27 * g_scale, ir.Y, iw - 29 * g_scale, ir.Height),
                             C_TEXT);
                }
                else
                {
                    const float contentWid = iconS + 3 * g_scale + textW;
                    const float x0 = x + (iw - contentWid) * 0.5f;
                    drawIcon(g, t, RectF(x0, ir.Y + (ir.Height - iconS) * 0.5f, iconS, iconS), ic);
                    drawText(g, g_fSmall, lbl,
                             RectF(x0 + iconS + 3 * g_scale, ir.Y,
                                   iw - (x0 - x) - iconS - 4 * g_scale, ir.Height),
                             hot ? C_TEXT : C_DIM);
                }
                x += iw + gap;
            }
        }

        // ---- page header: current page (CN + EN) and the page-wide 弹出 / 关闭 buttons
        {
            const float py = (float)(HDR() + TABROW());
            const float ph = (float)PAGEHDR();
            drawText(g, g_fSection, widen(kTabLabel[g_tab]),
                     RectF((float)PAD() + 2 * g_scale, py, 40 * g_scale, ph), C_TEXT);
            drawText(g, g_fSmall, widen(kTabLabelEn[g_tab]),
                     RectF((float)PAD() + 38 * g_scale, py, 84 * g_scale, ph), C_FAINT);
            drawText(g, g_fSmall, widen("· 弹出/关闭 = 本页全部分组"),
                     RectF((float)PAD() + 122 * g_scale, py, 240 * g_scale, ph),
                     Color(255, 110, 126, 136));
            for (int k = 0; k < 2; ++k)
            {
                const RECT r = pageBtnRect(k);
                const bool hot = (g_hover == 3000 + k);
                const RectF br((REAL)r.left, (REAL)r.top, (REAL)(r.right - r.left),
                               (REAL)(r.bottom - r.top));
                if (k == 0)   // 弹出 = aqua action
                {
                    fillRound(g, br, 8 * g_scale,
                              hot ? Color(255, 30, 66, 67) : Color(255, 24, 50, 52));
                    strokeRound(g, br, 8 * g_scale, hot ? C_AQUA : Color(255, 52, 120, 116), 1.0f);
                    drawText(g, g_fSmall, widen("弹出"), br, hot ? C_TEXT : C_AQUA,
                             StringAlignmentCenter);
                }
                else          // 关闭 = quiet
                {
                    fillRound(g, br, 8 * g_scale, hot ? Color(255, 40, 58, 68) : C_FILL2);
                    strokeRound(g, br, 8 * g_scale, hot ? C_AQUA_D : C_LINE, 1.0f);
                    drawText(g, g_fSmall, widen("关闭"), br, hot ? C_TEXT : C_DIM,
                             StringAlignmentCenter);
                }
            }
        }

        // ---- content, clipped
        g.SetClip(RectF((float)0, (float)(HDR() + TABROW() + PAGEHDR()),
                        (float)w, (float)(h - HDR() - TABROW() - PAGEHDR() - FOOT())));
        // folder cards behind the rows
        for (size_t c = 0; c < g_cards.size(); ++c)
        {
            RectF rc((REAL)g_cards[c].rc.left, (REAL)g_cards[c].rc.top,
                     (REAL)(g_cards[c].rc.right - g_cards[c].rc.left),
                     (REAL)(g_cards[c].rc.bottom - g_cards[c].rc.top));
            if (rc.Y > h || rc.Y + rc.Height < HDR()) continue;
            fillRound(g, rc, 12 * g_scale, Color(255, 20, 27, 36));
            strokeRound(g, rc, 12 * g_scale, Color(255, 38, 51, 63), 1.0f);
        }
        for (size_t i = 0; i < g_hits.size(); ++i)
        {
            const Hit& hh = g_hits[i];
            if (hh.part != 0) continue;
            Item& it = g_items[hh.idx];
            const float x = (float)contentX();
            const float cw = (float)contentW();
            const float top = (float)hh.rc.top;
            const float rh = (float)(hh.rc.bottom - hh.rc.top);
            if (top > h || top + rh < HDR()) continue;
            const bool hot = (g_hover == hh.idx);
            // Wave 14 (ux5) interaction feel: the row under the pointer / mouse button gets a
            // subtle raised fill and an aqua left tick, so hover vs press vs idle is readable at a
            // glance (the sliders additionally light their rail + value, see below).
            const bool rowHot = hot && (g_hoverPart == 0 || g_hoverPart == 1);
            const bool pressed = (g_press == hh.idx) || (g_drag == hh.idx);
            if ((rowHot || pressed) && (it.kind == K_SLIDER || it.kind == K_TOGGLE
                                        || it.kind == K_SELECT || it.kind == K_BUTTON
                                        || it.kind == K_CHIPS))
            {
                fillRound(g, RectF(x - 4 * g_scale, top + 1 * g_scale,
                                   cw + 8 * g_scale, rh - 2 * g_scale), 8 * g_scale,
                          pressed ? Color(255, 29, 47, 58) : Color(255, 23, 34, 45));
                SolidBrush tick(pressed ? C_AQUA : C_AQUA_D);
                g.FillRectangle(&tick, x - 5 * g_scale, top + rh * 0.28f,
                                2 * g_scale, rh * 0.44f);
            }

            switch (it.kind)
            {
            case K_FOLDER:
            {
                drawFolderIcon(g, RectF(x + 2 * g_scale, top + (rh - 15 * g_scale) * 0.5f,
                                        15 * g_scale, 15 * g_scale), C_AQUA);
                drawText(g, g_fSection, g_wlabel[hh.idx],
                         RectF(x + 24 * g_scale, top, cw - 98 * g_scale, rh), C_TEXT);
                // per-folder 关闭 (open) / 弹出 (folded) pill, left of the chevron. It is its own hit
                // (part 2), see folderPillRect(); clicking the rest of the header toggles too.
                {
                    const RECT pr = folderPillRect(hh.rc.top, hh.rc.bottom);
                    const bool hotPill = (hot && g_hoverPart == 2);
                    const RectF pb((REAL)pr.left, (REAL)pr.top, (REAL)(pr.right - pr.left),
                                   (REAL)(pr.bottom - pr.top));
                    if (it.open)
                    {
                        fillRound(g, pb, 7 * g_scale, hotPill ? Color(255, 40, 58, 68) : C_FILL2);
                        strokeRound(g, pb, 7 * g_scale, hotPill ? C_AQUA_D : C_LINE, 1.0f);
                        drawText(g, g_fSmall, widen("关闭"), pb, hotPill ? C_TEXT : C_DIM,
                                 StringAlignmentCenter);
                    }
                    else
                    {
                        fillRound(g, pb, 7 * g_scale,
                                  hotPill ? Color(255, 30, 66, 67) : Color(255, 24, 50, 52));
                        strokeRound(g, pb, 7 * g_scale,
                                    hotPill ? C_AQUA : Color(255, 52, 120, 116), 1.0f);
                        drawText(g, g_fSmall, widen("弹出"), pb, hotPill ? C_TEXT : C_AQUA,
                                 StringAlignmentCenter);
                    }
                }
                // chevron: down when open, right when collapsed
                const float cx = x + cw - 8 * g_scale, cy = top + rh * 0.5f;
                Pen p(C_FAINT, 1.5f);
                p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                if (it.open)
                {
                    g.DrawLine(&p, (REAL)(cx - 4 * g_scale), (REAL)(cy - 2 * g_scale),
                               (REAL)cx, (REAL)(cy + 2 * g_scale));
                    g.DrawLine(&p, (REAL)cx, (REAL)(cy + 2 * g_scale),
                               (REAL)(cx + 4 * g_scale), (REAL)(cy - 2 * g_scale));
                }
                else
                {
                    g.DrawLine(&p, (REAL)(cx - 2 * g_scale), (REAL)(cy - 4 * g_scale),
                               (REAL)(cx + 2 * g_scale), (REAL)cy);
                    g.DrawLine(&p, (REAL)(cx + 2 * g_scale), (REAL)cy,
                               (REAL)(cx - 2 * g_scale), (REAL)(cy + 4 * g_scale));
                }
                break;
            }
            case K_SECTION:
                drawText(g, g_fSub, g_wlabel[hh.idx],
                         RectF(x + 2 * g_scale, top + 4 * g_scale, cw, rh - 6 * g_scale), C_FAINT);
                break;

            case K_SLIDER:
            {
                const bool mod = isModified(it);
                const bool dragging = (g_drag == hh.idx);
                const bool trackHot = hot && g_hoverPart == 1;
                const float ty = top + 34 * g_scale;
                const float tw = cw;
                drawText(g, g_fLabel, g_wlabel[hh.idx],
                         RectF(x, top, cw - 96 * g_scale, 24 * g_scale), mod ? C_TEXT : C_DIM);
                if (it.restart)
                    drawText(g, g_fSmall, widen("重启"),
                             RectF(x + 4 * g_scale, top, cw - 96 * g_scale, 24 * g_scale),
                             C_SUN, StringAlignmentFar);
                formatValueW(it, g_wvalue[hh.idx & 511]);
                drawText(g, g_fValue, g_wvalue[hh.idx & 511], RectF(x, top, cw, 24 * g_scale),
                         (dragging || trackHot) ? C_AQUA : C_TEXT, StringAlignmentFar);
                // rail
                fillRound(g, RectF(x + 7 * g_scale, ty - 2 * g_scale,
                                   tw - 14 * g_scale, 4 * g_scale), 2 * g_scale,
                          (trackHot || dragging) ? Color(255, 52, 74, 88) : C_TRACK);
                const float p = valueToPos(it);
                const float fillW = (tw - 14 * g_scale) * p;
                if (fillW > 0.5f)
                    fillRoundH(g, RectF(x + 7 * g_scale, ty - 2 * g_scale, fillW, 4 * g_scale),
                               2 * g_scale, Color(255, 62, 190, 180), C_AQUA);
                // default tick
                if (mod && it.hi > it.lo)
                {
                    const float dt = (it.logScale && it.lo > 0.0f)
                        ? (float)(std::log(std::max(it.lo, it.def) / it.lo)
                                  / std::log(it.hi / it.lo))
                        : (it.def - it.lo) / (it.hi - it.lo);
                    const float dx = x + 7 * g_scale + (tw - 14 * g_scale) * dt;
                    SolidBrush tb(Color(180, 255, 184, 107));
                    g.FillRectangle(&tb, dx - 1 * g_scale, ty - 5 * g_scale,
                                    2 * g_scale, 10 * g_scale);
                }
                // thumb
                const float kx = x + 7 * g_scale + (tw - 14 * g_scale) * p;
                const float kr = (dragging ? 8.2f : (trackHot ? 7.6f : (hot ? 7.1f : 6.6f)))
                               * g_scale;
                if (hot || dragging || trackHot)
                {
                    // opaque ring instead of an alpha halo: GDI+ does not blend low alphas into
                    // this DIB, so the "glow" is an aqua outline, which also reads sharper.
                    const float rr = dragging ? 4.5f : 3.2f;
                    Pen ring(Color(255, dragging ? 90 : 58, dragging ? 210 : 168,
                                   dragging ? 200 : 160), dragging ? 2.2f * g_scale : 1.4f * g_scale);
                    g.DrawEllipse(&ring, kx - kr - rr * g_scale, ty - kr - rr * g_scale,
                                  (kr + rr * g_scale) * 2, (kr + rr * g_scale) * 2);
                }
                SolidBrush sh(Color(255, 6, 10, 14));
                g.FillEllipse(&sh, kx - kr, ty - kr + 1.5f * g_scale, kr * 2, kr * 2);
                SolidBrush kb(C_THUMB);
                g.FillEllipse(&kb, kx - kr, ty - kr, kr * 2, kr * 2);
                break;
            }
            case K_TOGGLE:
            {
                const bool mod = isModified(it);
                const float rx = x + 2 * g_scale;
                drawText(g, g_fLabel, g_wlabel[hh.idx], RectF(rx, top, cw - 72 * g_scale, rh),
                         mod ? C_TEXT : C_DIM);
                if (it.restart)
                    drawText(g, g_fSmall, widen("重启"),
                             RectF(rx + 4 * g_scale, top, cw - 72 * g_scale, rh),
                             C_SUN, StringAlignmentFar);
                const float sw = 34 * g_scale, shh = 20 * g_scale;
                const float sx = x + cw - sw, sy = top + (rh - shh) * 0.5f;
                const float kx0 = sx + 3 * g_scale;
                const float kx1 = sx + sw - 3 * g_scale - 14 * g_scale;
                bool on = (it.b && *it.b);
                fillRound(g, RectF(sx, sy, sw, shh), shh * 0.5f,
                          on ? C_AQUA_D
                             : ((hot || g_press == hh.idx) ? Color(255, 48, 68, 82) : C_TRACK));
                if (on) fillRound(g, RectF(sx + sw * 0.5f, sy, sw * 0.5f, shh), shh * 0.5f, C_AQUA);
                SolidBrush kb(on ? Color(255, 255, 255, 255) : Color(255, 217, 230, 234));
                g.FillEllipse(&kb, (on ? kx1 : kx0) - 1 * g_scale, sy + 3 * g_scale,
                              14 * g_scale, 14 * g_scale);
                break;
            }
            case K_SELECT:
            {
                const bool mod = isModified(it);
                drawText(g, g_fLabel, g_wlabel[hh.idx],
                         RectF(x + 2 * g_scale, top, cw, 22 * g_scale), mod ? C_TEXT : C_DIM);
                if (it.restart)
                    drawText(g, g_fSmall, widen("重启"),
                             RectF(x, top, cw - 2 * g_scale, 22 * g_scale), C_SUN,
                             StringAlignmentFar);
                const float sy = top + 26 * g_scale, sh2 = 34 * g_scale;
                fillRound(g, RectF(x, sy, cw, sh2), 9 * g_scale, C_SEG);
                strokeRound(g, RectF(x + 0.5f, sy + 0.5f, cw - 1, sh2 - 1), 9 * g_scale, C_LINE, 1.0f);
                const int n = (it.nopts > 0) ? it.nopts : 1;
                const float cwid = (cw - 6 * g_scale) / (float)n;
                const int cur = it.sel ? *it.sel : 0;
                if (cur >= 0 && cur < n)
                {
                    RectF ir(x + 3 * g_scale + cwid * cur, sy + 3 * g_scale,
                             cwid, sh2 - 6 * g_scale);
                    fillRoundV(g, ir, 7 * g_scale, Color(255, 30, 66, 67), Color(255, 20, 45, 48));
                    strokeRound(g, ir, 7 * g_scale, Color(255, 74, 158, 152), 1.0f);
                }
                for (int k = 0; k < n; ++k)
                {
                    RectF cr(x + 3 * g_scale + cwid * k, sy + 3 * g_scale,
                             cwid, sh2 - 6 * g_scale);
                    drawText(g, g_fSmall, widen(it.opts[k]), cr,
                             (k == cur) ? C_TEXT : C_FAINT, StringAlignmentCenter);
                }
                break;
            }
            case K_BUTTON:
            {
                RectF br(x, top + 5 * g_scale, cw, rh - 10 * g_scale);
                const bool btnHot = hot || g_press == hh.idx;
                fillRound(g, br, 9 * g_scale,
                          (g_press == hh.idx) ? Color(255, 34, 70, 72)
                                              : (btnHot ? Color(255, 40, 58, 68) : C_FILL2));
                strokeRound(g, br, 9 * g_scale, btnHot ? C_AQUA_D : C_LINE, 1.0f);
                drawText(g, g_fLabel, g_wlabel[hh.idx], br, btnHot ? C_TEXT : C_DIM,
                         StringAlignmentCenter);
                break;
            }
            case K_INFO:
            {
                drawText(g, g_fLabel, g_wlabel[hh.idx], RectF(x + 2 * g_scale, top, cw * 0.6f, rh),
                         C_FAINT);
                if (it.info)
                {
                    std::wstring v = widen(it.info());
                    drawText(g, g_fValue, v, RectF(x, top, cw - 2 * g_scale, rh), C_DIM,
                             StringAlignmentFar);
                }
                break;
            }
            case K_CHIPS:
            {
                const float chipW = (cw - 3 * g_scale * (it.nopts - 1))
                                  / (float)(it.nopts > 0 ? it.nopts : 1);
                for (int k = 0; k < it.nopts; ++k)
                {
                    RectF cr(x + (chipW + 3 * g_scale) * k, top + 6 * g_scale,
                             chipW, rh - 16 * g_scale);
                    const bool hotc = (g_hotChip == hh.idx * 100 + k);
                    // B7: derived from the live values, not a sticky index: the highlight follows
                    // the sea state (presetMatch returns -1 for a custom setting).
                    const bool selc = (presetMatch() == k);
                    if (selc)
                    {
                        fillRoundV(g, cr, 10 * g_scale, Color(255, 30, 66, 67),
                                   Color(255, 20, 45, 48));
                        strokeRound(g, cr, 10 * g_scale, Color(255, 74, 158, 152), 1.0f);
                    }
                    else
                    {
                        fillRound(g, cr, 10 * g_scale,
                                  hotc ? Color(255, 30, 42, 53) : Color(255, 22, 31, 41));
                        strokeRound(g, cr, 10 * g_scale,
                                    hotc ? C_EDGE : Color(255, 30, 38, 48), 1.0f);
                    }
                    drawText(g, g_fLabel, widen(it.opts[k]), cr,
                             selc ? C_TEXT : (hotc ? C_DIM : C_FAINT), StringAlignmentCenter);
                }
                break;
            }
            case K_NOTE:
            {
                // notes wrap (CJK breaks per character), so the paragraph can be read without
                // hovering anything
                SolidBrush br(C_FAINT);
                StringFormat sf;
                sf.SetAlignment(StringAlignmentNear);
                sf.SetLineAlignment(StringAlignmentNear);
                sf.SetTrimming(StringTrimmingNone);
                RectF rc(x + 2 * g_scale, top + 6 * g_scale, cw - 4 * g_scale,
                         rh - (float)(12 * g_scale));
                g.DrawString(g_wlabel[hh.idx].c_str(), -1, g_fSmall, rc, &sf, &br);
                break;
            }
            }
        }
        g.ResetClip();

        // ---- scrollbar
        if (g_contentH > g_viewH)
        {
            const float trackTop = (float)(HDR() + TABROW() + PAGEHDR()) + 6 * g_scale;
            const float trackH = (float)(h - HDR() - TABROW() - PAGEHDR() - FOOT())
                               - 12 * g_scale;
            const float frac = (float)g_viewH / (float)g_contentH;
            const float bh = std::max(28.0f * g_scale, trackH * frac);
            const float maxScroll = (float)(g_contentH - g_viewH);
            const float t = maxScroll > 0 ? (float)g_scroll / maxScroll : 0.0f;
            fillRound(g, RectF((float)w - 5 * g_scale, trackTop + (trackH - bh) * t,
                               3 * g_scale, bh), 1.5f * g_scale, Color(255, 96, 140, 150));
        }

        // ---- footer: key hints
        {
            const float fy = (float)(h - FOOT());
            Pen ln(C_LINE, 1.0f);
            g.DrawLine(&ln, (REAL)PAD(), (REAL)fy + 0.5f, (REAL)(w - PAD()), (REAL)fy + 0.5f);
            float x = (float)PAD();
            const struct { const char* key; const char* red; const char* rest; } hints[] = {
                { "H", "隐藏/弹出", 0 },                  // H toggles the card; on the mini bar it pops out
                { "F1", "控制", 0 },                      // 控制表 (reference UI.js:2106)
                { "P", "拍照", 0 }                        // 拍照模式
            };
            for (int k = 0; k < 3; ++k)
            {
                RectF kr(x, fy + 7 * g_scale, 26 * g_scale, 20 * g_scale);
                fillRound(g, kr, 5 * g_scale, Color(255, 30, 38, 48));
                strokeRound(g, kr, 5 * g_scale, Color(255, 44, 58, 70), 1.0f);
                drawText(g, g_fSmall, widen(hints[k].key), kr, C_DIM, StringAlignmentCenter);
                const std::wstring lbl = widen(hints[k].red);
                drawText(g, g_fSmall, lbl, RectF(x + 31 * g_scale, fy + 7 * g_scale,
                                                 90 * g_scale, 20 * g_scale), C_FAINT);
                x += 31 * g_scale + 22 * g_scale + 78 * g_scale;
            }
        }
    }

    blitToWindow(w, h);
}

static void invalidate()
{
    if (g_win) InvalidateRect(g_win, 0, FALSE);
}

// ------------------------------------------------------------------ screenshot dump
static void savePng(const char* path)
{
    if (!g_bufBits || g_bufW <= 0) return;
    Bitmap bmp(g_bufW, g_bufH, g_bufW * 4, PixelFormat32bppRGB, (BYTE*)g_bufBits);
    CLSID png = { 0x557CF406, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E } };
    bmp.Save(widen(path).c_str(), &png, 0);
}

static bool dumpAllTabs(const char* prefix)
{
    if (!g_win) return false;
    std::string pre(prefix);
    for (int t = 0; t < 32; ++t) g_tabScroll[t] = 0;
    char path[512];
    auto save = [&](const char* suffix)
    {
        std::snprintf(path, sizeof(path), "%s_%s.png", pre.c_str(), suffix);
        savePng(path);
    };
    for (int t = 0; t < kTabCount; ++t)
    {
        g_tab = t;
        g_scroll = 0;
        g_hover = -1;
        g_hoverPart = 0;
        g_drag = -1;
        resizeToPage();
        layout();
        paint();
        std::snprintf(path, sizeof(path), "%s_tab%d.png", pre.c_str(), t);
        savePng(path);
    }
    // hover + active states on the first page: the first slider is the target.
    {
        g_tab = 0;
        g_scroll = 0;
        g_drag = -1;
        g_hover = -1;
        g_hoverPart = 0;
        resizeToPage();
        layout();
        int target = -1;
        for (int i = g_tabFirst[0]; i < g_tabFirst[1]; ++i)
            if (g_items[i].kind == K_SLIDER) { target = i; break; }
        if (target >= 0)
        {
            g_hover = target;
            g_hoverPart = 0;
            paint();
            save("hover");
            g_drag = target;
            paint();
            save("active");
            g_drag = -1;
            g_hover = -1;
        }
    }
    // New chrome button hover states (top-bar 关闭, page 弹出/关闭, first folder's 关闭 pill).
    {
        g_tab = 0;
        g_scroll = 0;
        g_drag = -1;
        g_hover = -1;
        g_hoverPart = 0;
        resizeToPage();
        layout();
        int folder = -1;
        for (int i = g_tabFirst[0]; i < g_tabFirst[1]; ++i)
            if (g_items[i].kind == K_FOLDER) { folder = i; break; }
        g_hover = 1000; g_hoverPart = 0; paint(); save("hover_close");
        g_hover = 3000; paint(); save("hover_pagepop");
        g_hover = 3001; paint(); save("hover_pageclose");
        if (folder >= 0) { g_hover = folder; g_hoverPart = 2; paint(); save("hover_folderpill"); }
        g_hover = -1; g_hoverPart = 0;
    }
    // First folder folded (关闭) then popped out again (弹出). Both are scripted clicks on the pill
    // centre, resolved through hitTest() by panelScriptClick(), so a wrong pill rect would show up
    // as an unchanged state (and the warning below).
    {
        int folder = -1;
        for (int i = g_tabFirst[0]; i < g_tabFirst[1]; ++i)
            if (g_items[i].kind == K_FOLDER) { folder = i; break; }
        if (folder >= 0)
        {
            if (!panelScriptClick(folder) || g_items[folder].open)
                OSG_WARN << "[Tidewater] panel dump: folder 关闭 click missed (item " << folder
                         << ")" << std::endl;
            g_scroll = 0; g_hover = -1; g_hoverPart = 0;
            resizeToPage(); layout(); paint(); save("folderclosed");
            if (!panelScriptClick(folder) || !g_items[folder].open)
                OSG_WARN << "[Tidewater] panel dump: folder 弹出 click missed (item " << folder
                         << ")" << std::endl;
            resizeToPage(); layout(); paint(); save("folderopen");
        }
    }
    // Page-wide 关闭 (fold every group) and 弹出 (expand every group): scripted clicks on the page
    // header buttons (-4 = 关闭, -3 = 弹出).
    {
        if (!panelScriptClick(-4))
            OSG_WARN << "[Tidewater] panel dump: page 关闭 click missed" << std::endl;
        g_hover = -1; g_hoverPart = 0;
        paint(); save("pageclosed");
        if (!panelScriptClick(-3))
            OSG_WARN << "[Tidewater] panel dump: page 弹出 click missed" << std::endl;
        paint(); save("pageopen");
    }
    // Top-bar 关闭 -> mini bar; the bar's 弹出 -> full card again. Scripted clicks: -1 header 关闭,
    // -2 mini-bar 弹出.
    {
        if (!panelScriptClick(-1) || !g_collapsed)
            OSG_WARN << "[Tidewater] panel dump: top-bar 关闭 click missed" << std::endl;
        g_hover = -1; g_hoverPart = 0;
        paint(); save("mini");
        g_hover = 1002; paint(); save("mini_hover");
        g_hover = -1;
        if (!panelScriptClick(-2) || g_collapsed)
            OSG_WARN << "[Tidewater] panel dump: mini-bar 弹出 click missed" << std::endl;
        g_tab = 0; g_scroll = 0; g_hover = -1; g_hoverPart = 0;
        resizeToPage(); layout(); paint(); save("popout");
    }
    // Wave 14 (ux5): the new 显示 page. Hover + drag the 鼠标灵敏度 slider (rail/value light up),
    // press the 全屏 button, and scroll the page to its bottom (960x540 scroll evidence).
    {
        g_tab = kTabCount - 1; g_scroll = 0; g_drag = -1; g_press = -1; g_hover = -1;
        g_hoverPart = 0;
        resizeToPage(); layout();
        int target = -1, full = -1;
        for (int i = g_tabFirst[g_tab]; i < g_tabFirst[g_tab + 1]; ++i)
        {
            if (g_items[i].kind == K_SLIDER && target < 0
                && std::strstr(g_items[i].label, "灵敏度")) target = i;
            if (g_items[i].kind == K_TOGGLE && full < 0
                && std::strstr(g_items[i].label, "全屏")) full = i;
        }
        if (target >= 0)
        {
            // Scroll so the 操作手感 group is on screen at 960x540, then hover/drag its first slider.
            g_scroll = (int)(430 * g_scale);
            layout();
            g_hover = target; g_hoverPart = 1; paint(); save("display_hover");
            g_drag = target; g_hoverPart = 1; paint(); save("display_active");
            g_drag = -1; g_hover = -1; g_hoverPart = 0;
        }
        if (full >= 0)
        {
            g_scroll = 0; layout(); g_hover = -1; g_hoverPart = 0;
            g_press = full; paint(); save("display_press"); g_press = -1;
        }
        g_scroll = 100000; layout(); g_hover = -1; g_hoverPart = 0; paint(); save("display_bottom");
        g_scroll = 0; g_tab = 0; g_hover = -1; g_hoverPart = 0;
        resizeToPage(); layout();
    }
    OSG_NOTICE << "[Tidewater] panel dumped: " << pre << "_tab0.." << (kTabCount - 1) << ".png"
               << " + hover/active + hover_close/pagepop/pageclose/folderpill + folderclosed/open"
               << " + pageclosed/open + mini/mini_hover + popout + display_hover/active/press/bottom"
               << std::endl;
    return true;
}

// ------------------------------------------------------------------ hit testing
static int hitTest(int x, int y, int* part)
{
    if (part) *part = 0;
    // The mini bar is one big 弹出 button: a click anywhere on it restores the card.
    if (g_collapsed)
    {
        RECT rc;
        GetClientRect(g_win, &rc);
        return (x >= 0 && x < rc.right && y >= 0 && y < rc.bottom) ? 1002 : -1;
    }
    if (y < HDR())
    {
        if (inRect(headerCloseRect(), x, y)) return 1000;
        if (inRect(headerXRect(), x, y)) return 1001;
        return -1;
    }
    if (y < HDR() + TABROW())
    {
        const float tx = (float)PAD() - 4 * g_scale;
        const float tw = (float)contentW() + 8 * g_scale;
        const int n = kTabCount;
        const float gap = 2 * g_scale;
        const float actW = 78 * g_scale;
        const float inner = tw - 8 * g_scale;
        const float inW = (inner - gap * (n - 1) - actW) / (float)(n - 1);
        float ax = tx + 4 * g_scale;
        for (int t = 0; t < n; ++t)
        {
            const float iw = (t == g_tab) ? actW : inW;
            if (x >= ax && x < ax + iw) return 2000 + t;
            ax += iw + gap;
        }
        return -1;
    }
    if (y < HDR() + TABROW() + PAGEHDR())
    {
        if (inRect(pageBtnRect(0), x, y)) return 3000;   // 弹出 = expand all groups on this page
        if (inRect(pageBtnRect(1), x, y)) return 3001;   // 关闭 = fold all groups on this page
        return -1;
    }
    for (int i = (int)g_hits.size() - 1; i >= 0; --i)
    {
        const Hit& h = g_hits[i];
        if (x >= h.rc.left && x < h.rc.right && y >= h.rc.top && y < h.rc.bottom)
        {
            if (part) *part = h.part;
            return h.idx;
        }
    }
    return -1;
}

static void switchTab(int t)
{
    if (t < 0 || t >= kTabCount) return;
    // Wave 14 (ux5): remember where each page was scrolled, so Tab / tab clicks come back to the
    // same place (and the last page + scroll survive hiding / collapsing the panel).
    if (g_tab >= 0 && g_tab < 32) g_tabScroll[g_tab] = g_scroll;
    g_tab = t;
    g_scroll = (t >= 0 && t < 32) ? g_tabScroll[t] : 0;
    g_hover = -1;
    g_hoverPart = 0;
    resizeToPage();
    layout();
    invalidate();
}

// Wave 15 (ux6): TW_PANELACT can address any control on any page, not only what happens to be on
// screen. Switch to the item's page and scroll its row into the visible area before the action is
// applied (the caller then paints / screenshots the page that actually contains the control).
static void panelRevealItem(int idx)
{
    if (!g_win || idx < 0 || idx >= (int)g_items.size()) return;
    int tab = 0;
    while (tab + 1 < (int)g_tabFirst.size() && idx >= g_tabFirst[tab + 1]) ++tab;
    const int tabBefore = g_tab, scrollBefore = g_scroll;
    if (g_tab != tab) switchTab(tab);
    // Same walk as layout(): top of the item's row in content coordinates (scroll = 0).
    int y = HDR() + TABROW() + PAGEHDR() + (int)(6 * g_scale);
    bool open = true, first = true;
    int rowTop = y, rh = rowHeight(g_items[idx].kind);
    for (int i = g_tabFirst[tab]; i <= idx; ++i)
    {
        const Item& it = g_items[i];
        if (it.kind == K_FOLDER)
        {
            if (!first) y += (int)(8 * g_scale);
            first = false;
            open = it.open;
            if (i == idx) { rowTop = y; rh = rowHeight(K_FOLDER); break; }
            y += rowHeight(K_FOLDER);
        }
        else if (open)
        {
            if (i == idx) { rowTop = y; rh = rowHeight(it.kind); break; }
            y += rowHeight(it.kind);
        }
    }
    RECT rc;
    GetClientRect(g_win, &rc);
    const int viewTop = HDR() + TABROW() + PAGEHDR() + (int)(6 * g_scale);
    const int viewH = rc.bottom - viewTop - FOOT() - (int)(6 * g_scale);
    if (g_scroll > rowTop - viewTop - (int)(6 * g_scale))
        g_scroll = rowTop - viewTop - (int)(6 * g_scale);
    if (g_scroll < rowTop + rh - (viewTop + viewH) + (int)(8 * g_scale))
        g_scroll = rowTop + rh - (viewTop + viewH) + (int)(8 * g_scale);
    if (g_scroll < 0) g_scroll = 0;
    resizeToPage();
    layout();
    if (g_tab != tabBefore || g_scroll != scrollBefore)
        OSG_NOTICE << "[Tidewater] panel reveal: item " << idx << " -> page " << kTabLabel[g_tab]
                   << " scroll " << g_scroll << std::endl;
    invalidate();
}

static void activate(int idx, int x, int part)
{
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Item& it = g_items[idx];
    if (it.kind == K_FOLDER)
    {
        it.open = !it.open;
        resizeToPage();          // the card hugs the page height, so folding a group shrinks it too
        layout();
        invalidate();
        return;
    }
    if (it.kind == K_SLIDER)
    {
        const float t = (float)(x - (contentX() + 7 * g_scale))
                      / (float)(contentW() - 14 * g_scale);
        g_drag = idx;
        SetCapture(g_win);
        posToValue(it, t);
        invalidate();
    }
    else if (it.kind == K_TOGGLE && it.b)
    {
        *it.b = !*it.b;
        if (it.fn) it.fn();
        invalidate();
    }
    else if (it.kind == K_SELECT && it.sel)
    {
        const float cwid = (float)(contentW() - 6 * g_scale) / (float)it.nopts;
        const int chip = (int)std::floor((x - contentX() - 3 * g_scale) / cwid);
        if (chip >= 0 && chip < it.nopts)
        {
            *it.sel = chip;
            if (it.fn) it.fn();
        }
        invalidate();
    }
    else if (it.kind == K_BUTTON && it.fn) { it.fn(); invalidate(); }
    else if (it.kind == K_CHIPS && it.fnIdx)
    {
        const float chipW = (float)(contentW() - 3 * g_scale * (it.nopts - 1))
                          / (float)(it.nopts > 0 ? it.nopts : 1);
        const int chip = (int)std::floor((x - contentX()) / (chipW + 3 * g_scale));
        if (chip >= 0 && chip < it.nopts) { it.fnIdx(chip); invalidate(); }
    }
}

// One mouse-down on the card: tabs, page 弹出/关闭, rows and the per-folder pill. Shared by the real
// WM_LBUTTONDOWN path and the scripted TW_PANELACT clicks, so the scripted evidence goes through the
// same hit testing and the same handlers the mouse does.
static void panelClickAt(int x, int y)
{
    if (!g_win) return;
    if (g_collapsed) { panelExpand(); return; }
    if (y < HDR())
    {
        const int idx = hitTest(x, y, 0);
        if (idx == 1000 || idx == 1001) panelCollapse();
        return;
    }
    if (y < HDR() + TABROW())
    {
        const int idx = hitTest(x, y, 0);
        if (idx >= 2000 && idx < 3000) switchTab(idx - 2000);
        return;
    }
    if (y < HDR() + TABROW() + PAGEHDR())
    {
        const int idx = hitTest(x, y, 0);
        if (idx == 3000) panelFoldAll(true);
        else if (idx == 3001) panelFoldAll(false);
        return;
    }
    int part = 0;
    const int idx = hitTest(x, y, &part);
    activate(idx, x, part);
}

// Scripted click used by TW_PANELACT. Negative ids address the panel chrome through the same
// rectangles hitTest() uses: -1 top-bar 关闭, -2 mini-bar 弹出, -3 page 弹出, -4 page 关闭.
// A non-negative id is an item index; for a folder the centre of its 关闭/弹出 pill is clicked.
static bool panelScriptClick(int id)
{
    if (!g_win) return false;
    RECT r;
    if (id == -1) r = headerCloseRect();
    else if (id == -2) r = miniPopupRect();
    else if (id == -3) r = pageBtnRect(0);
    else if (id == -4) r = pageBtnRect(1);
    else if (id >= 0)
    {
        bool found = false;
        for (size_t i = 0; i < g_hits.size(); ++i)
            if (g_hits[i].idx == id && g_hits[i].part == 2)
            {
                r = g_hits[i].rc;
                found = true;
                break;
            }
        if (!found) return false;
    }
    else return false;
    panelClickAt((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    return true;
}

// ------------------------------------------------------------------ window proc
static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        paint();
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
    {
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (g_dragWin && (w & MK_LBUTTON))
        {
            POINT pt; pt.x = x; pt.y = y;
            ClientToScreen(h, &pt);
            SetWindowPos(h, 0, pt.x - g_dragWinX, pt.y - g_dragWinY, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (g_drag >= 0)
        {
            const float t = (float)(x - (contentX() + 7 * g_scale))
                          / (float)(contentW() - 14 * g_scale);
            posToValue(g_items[g_drag], t);
            invalidate();
            return 0;
        }
        int part = 0;
        const int idx = hitTest(x, y, &part);
        int hov = -1;
        if (idx >= 1000) { hov = idx; g_hotChip = -1; }
        else if (idx >= 0)
        {
            hov = idx;
            if (g_items[idx].kind == K_CHIPS)
            {
                const float chipW = (float)(contentW() - 3 * g_scale * (g_items[idx].nopts - 1))
                                  / (float)(g_items[idx].nopts > 0 ? g_items[idx].nopts : 1);
                const int chip = (int)std::floor((x - contentX()) / (chipW + 3 * g_scale));
                g_hotChip = idx * 100 + chip;
            }
            else g_hotChip = -1;
        }
        else g_hotChip = -1;
        if (hov != g_hover || part != g_hoverPart)
        {
            g_hover = hov;
            g_hoverPart = part;
            invalidate();
        }
        SetCursor(LoadCursor(0, idx >= 0 ? IDC_HAND : IDC_ARROW));
        return 0;
    }
    case WM_LBUTTONDOWN:
    {
        SetCapture(h);
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        if (g_collapsed)   // the mini bar is one big 弹出 button
        {
            panelExpand();
            ReleaseCapture();
            return 0;
        }
        if (y < HDR())
        {
            const int idx = hitTest(x, y, 0);
            if (idx == 1000 || idx == 1001)
            {
                panelCollapse();
                ReleaseCapture();
                return 0;
            }
            g_dragWin = true;
            g_dragWinX = x; g_dragWinY = y;
            return 0;
        }
        {
            // Pressed-row feedback for the real mouse path (TW_PANELACT clicks skip this, so a
            // scripted click never leaves a row stuck in the pressed state).
            const int idx = hitTest(x, y, 0);
            if (idx >= 0 && idx < (int)g_items.size()) g_press = idx;
        }
        panelClickAt(x, y);
        return 0;
    }
    case WM_LBUTTONUP:
        if (g_drag >= 0) { g_drag = -1; }
        g_press = -1;
        g_dragWin = false;
        ReleaseCapture();
        invalidate();
        return 0;
    case WM_MOUSEWHEEL:
    {
        if (g_collapsed) return 0;
        const int delta = GET_WHEEL_DELTA_WPARAM(w);
        g_scroll -= (delta / 120) * (int)(54 * g_scale);
        layout();
        invalidate();
        return 0;
    }
    case WM_CLOSE: ShowWindow(h, SW_HIDE); return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

// ------------------------------------------------------------------ public
static void add(const Item& it) { g_items.push_back(it); }

static void folder(const char* label)
{
    Item it; it.kind = K_FOLDER; it.label = label; it.open = true;
    it.group = (int)g_items.size();
    add(it);
}

static void label(const char* text)
{
    Item it; it.kind = K_SECTION; it.label = text;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void noteRow(const char* text)
{
    Item it; it.kind = K_NOTE; it.label = text;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void slider(const char* label_, float* f, float lo, float hi, float step,
                   int fmt = 0, const char* unit = "", bool logScale = false,
                   void (*fn)() = 0, bool restart = false)
{
    Item it; it.kind = K_SLIDER; it.label = label_; it.f = f; it.lo = lo; it.hi = hi;
    it.step = step; it.fmt = fmt; it.unit = unit; it.logScale = logScale; it.fn = fn;
    it.restart = restart; it.def = *f;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void toggle(const char* label_, bool* b, void (*fn)() = 0, bool restart = false)
{
    Item it; it.kind = K_TOGGLE; it.label = label_; it.b = b; it.fn = fn;
    it.restart = restart; it.defBool = *b;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void selectRow(const char* label_, int* sel, const char* const* opts, int n,
                      void (*fn)() = 0, bool restart = false)
{
    Item it; it.kind = K_SELECT; it.label = label_; it.sel = sel; it.opts = opts; it.nopts = n;
    it.fn = fn; it.restart = restart;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void button(const char* label_, void (*fn)())
{
    Item it; it.kind = K_BUTTON; it.label = label_; it.fn = fn;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void infoRow(const char* label_, const char* (*fn)())
{
    Item it; it.kind = K_INFO; it.label = label_; it.info = fn;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

static void chips(const char* const* opts, int n, void (*fn)(int))
{
    Item it; it.kind = K_CHIPS; it.label = ""; it.opts = opts; it.nopts = n; it.fnIdx = fn;
    it.group = (g_items.empty() ? -1 : g_items.back().group);
    add(it);
}

#endif // _WIN32

#endif // TW_PANEL_INC
