#include <OpenThreads/ScopedLock>
#include <osg/Version>
#include <osg/io_utils>
#include <osg/ImageUtils>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

#define TVG_STATIC
#include "3rdparty/thorvg/inc/thorvg.h"
#include "Drawer2D.h"

using namespace osgVerse;

namespace
{
    static const float PI = 3.14159265358979323846f;

    static inline uint8_t colorByte(float v)
    {
        if (v <= 0.0f) return 0;
        if (v >= 1.0f) return 255;
        return (uint8_t)(v * 255.0f + 0.5f);
    }

    static osg::Matrix3 identity3()
    {
        osg::Matrix3 m; m.makeIdentity(); return m;
    }

    static osg::Matrix3 translate3(float x, float y)
    {
        osg::Matrix3 m; m.makeIdentity(); m(2, 0) = x; m(2, 1) = y; return m;
    }

    static osg::Matrix3 scale3(float x, float y)
    {
        osg::Matrix3 m; m.makeIdentity(); m(0, 0) = x; m(1, 1) = y; return m;
    }

    static osg::Matrix3 rotate3(float angle)
    {
        float c = std::cos(angle), s = std::sin(angle);
        osg::Matrix3 m; m.makeIdentity();
        m(0, 0) = c; m(0, 1) = s; m(1, 0) = -s; m(1, 1) = c; return m;
    }

    static osg::Matrix3 multiply3(const osg::Matrix3& a, const osg::Matrix3& b)
    {
        osg::Matrix3 r;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
            {
                float v = 0.0f;
                for (int k = 0; k < 3; ++k) v += a(i, k) * b(k, j);
                r(i, j) = v;
            }
        return r;
    }

    // osg::Matrix3 stores a row-vector transform with translation in row 2,
    // while ThorVG reads points as x' = x*e11 + y*e12 + e13, so the matrix is transposed.
    static tvg::Matrix toTvgMatrix(const osg::Matrix3& m)
    {
        tvg::Matrix t;
        t.e11 = m(0, 0); t.e12 = m(1, 0); t.e13 = m(2, 0);
        t.e21 = m(0, 1); t.e22 = m(1, 1); t.e23 = m(2, 1);
        t.e31 = 0.0f;    t.e32 = 0.0f;    t.e33 = 1.0f;
        return t;
    }

    static tvg::BlendMethod toTvgBlend(Drawer2D::BlendMode m)
    {
        switch (m)
        {
        case Drawer2D::Multiply: return tvg::BlendMethod::Multiply;
        case Drawer2D::Screen: return tvg::BlendMethod::Screen;
        case Drawer2D::Overlay: return tvg::BlendMethod::Overlay;
        case Drawer2D::Darken: return tvg::BlendMethod::Darken;
        case Drawer2D::Lighten: return tvg::BlendMethod::Lighten;
        case Drawer2D::HardLight: return tvg::BlendMethod::HardLight;
        case Drawer2D::SoftLight: return tvg::BlendMethod::SoftLight;
        case Drawer2D::Difference: return tvg::BlendMethod::Difference;
        case Drawer2D::Exclusion: return tvg::BlendMethod::Exclusion;
        case Drawer2D::Plus: return tvg::BlendMethod::Add;
        default: return tvg::BlendMethod::Normal;
        }
    }

    static bool isSupportedBlend(Drawer2D::BlendMode m)
    {
        switch (m)
        {
        case Drawer2D::SourceOver: case Drawer2D::Multiply: case Drawer2D::Screen:
        case Drawer2D::Overlay: case Drawer2D::Darken: case Drawer2D::Lighten:
        case Drawer2D::HardLight: case Drawer2D::SoftLight: case Drawer2D::Difference:
        case Drawer2D::Exclusion: case Drawer2D::Plus: return true;
        default: return false;
        }
    }

    static tvg::FillSpread toTvgSpread(DrawerStyleData::ExtendMode e)
    {
        switch (e)
        {
        case DrawerStyleData::REPEAT: case DrawerStyleData::PAD_REPEAT:
        case DrawerStyleData::REPEAT_PAD: case DrawerStyleData::REPEAT_MIRROR:
            return tvg::FillSpread::Repeat;
        case DrawerStyleData::MIRROR: case DrawerStyleData::PAD_MIRROR:
        case DrawerStyleData::MIRROR_PAD: case DrawerStyleData::MIRROR_REPEAT:
            return tvg::FillSpread::Reflect;
        default: return tvg::FillSpread::Pad;
        }
    }

    static tvg::StrokeCap toTvgCap(int cap)
    {
        switch (cap)
        {
        case 1: return tvg::StrokeCap::Square;
        case 2: case 3: return tvg::StrokeCap::Round;  // 3 is not supported, use the nearest one
        default: return tvg::StrokeCap::Butt;
        }
    }

    static tvg::StrokeJoin toTvgJoin(int join)
    {
        switch (join)
        {
        case 2: case 4: return tvg::StrokeJoin::Round;
        case 3: return tvg::StrokeJoin::Bevel;
        default: return tvg::StrokeJoin::Miter;
        }
    }

    static tvg::Fill* createGradient(const DrawerStyleData& sd)
    {
        tvg::Fill* fill = NULL;
        if (sd.type == DrawerStyleData::LINEAR_GRADIENT)
        {
            tvg::LinearGradient* g = tvg::LinearGradient::gen();
            g->linear(sd.gradient[0], sd.gradient[1], sd.gradient[2], sd.gradient[3]);
            fill = g;
        }
        else if (sd.type == DrawerStyleData::RADIAL_GRADIENT)
        {
            tvg::RadialGradient* g = tvg::RadialGradient::gen();
            // osgVerse stores (start, radius0, end, radius1), ThorVG wants (center, r, focal, fr)
            g->radial(sd.gradient[2], sd.gradient[3], sd.gradient2[1],
                      sd.gradient[0], sd.gradient[1], sd.gradient2[0]);
            fill = g;
        }
        else return NULL;

        std::vector<tvg::Fill::ColorStop> stops;
        for (std::map<float, osg::Vec4f>::const_iterator itr = sd.gradientStops.begin();
             itr != sd.gradientStops.end(); ++itr)
        {
            tvg::Fill::ColorStop stop;
            stop.offset = itr->first;
            stop.r = colorByte(itr->second[0]); stop.g = colorByte(itr->second[1]);
            stop.b = colorByte(itr->second[2]); stop.a = colorByte(itr->second[3]);
            stops.push_back(stop);
        }
        if (!stops.empty()) fill->colorStops(stops.data(), (uint32_t)stops.size());
        fill->spread(toTvgSpread(sd.extending));
        fill->transform(toTvgMatrix(sd.transform));
        return fill;
    }

    static bool applyFill(tvg::Shape* shape, const DrawerStyleData& sd)
    {
        if (sd.type == DrawerStyleData::COLOR)
        {
            shape->fill(colorByte(sd.color[0]), colorByte(sd.color[1]),
                        colorByte(sd.color[2]), colorByte(sd.color[3]));
            return true;
        }

        tvg::Fill* fill = createGradient(sd);
        if (!fill) return false;
        shape->fill(fill); return true;
    }

    static bool applyStroke(tvg::Shape* shape, const DrawerStyleData& sd)
    {
        if (sd.type == DrawerStyleData::COLOR)
        {
            shape->strokeFill(colorByte(sd.color[0]), colorByte(sd.color[1]),
                              colorByte(sd.color[2]), colorByte(sd.color[3]));
            return true;
        }

        tvg::Fill* fill = createGradient(sd);
        if (!fill) return false;
        shape->strokeFill(fill); return true;
    }

    static const uint8_t* getImageRGBA(const osg::Image* image, uint32_t& w, uint32_t& h,
                                       std::vector<uint32_t>& storage)
    {
        if (!image || image->getDataType() != GL_UNSIGNED_BYTE) return NULL;
        w = (uint32_t)image->s(); h = (uint32_t)image->t();
        const uint8_t* src = image->data();
        if (!src || w < 1 || h < 1) return NULL;

        const size_t count = (size_t)w * h;
        if (image->getPixelFormat() == GL_RGBA) return src;
        else if (image->getPixelFormat() == GL_RGB)
        {
            storage.resize(count);
            uint8_t* dst = (uint8_t*)storage.data();
            for (size_t i = 0; i < count; ++i)
            {
                dst[i * 4 + 0] = src[i * 3 + 0]; dst[i * 4 + 1] = src[i * 3 + 1];
                dst[i * 4 + 2] = src[i * 3 + 2]; dst[i * 4 + 3] = 255;
            }
            return dst;
        }
        else if (image->getPixelFormat() == GL_LUMINANCE ||
                 image->getPixelFormat() == GL_ALPHA || image->getPixelFormat() == GL_RED)
        {
            storage.resize(count);
            uint8_t* dst = (uint8_t*)storage.data();
            for (size_t i = 0; i < count; ++i)
            {
                dst[i * 4 + 0] = dst[i * 4 + 1] = dst[i * 4 + 2] = 255;
                dst[i * 4 + 3] = src[i];
            }
            return dst;
        }

        OSG_WARN << "[Drawer2D] Unsupported image pixel format: " << image->getPixelFormat() << std::endl;
        return NULL;
    }

    static bool getImageRGBATopDown(const osg::Image* image, const osg::Vec4f& uvRect,
                                    std::vector<uint32_t>& pixels, int& cw, int& ch)
    {
        cw = ch = 0;
        uint32_t w = 0, h = 0; std::vector<uint32_t> storage;
        const uint8_t* rgba = getImageRGBA(image, w, h, storage);
        if (!rgba) return false;

        float u0 = std::max(0.0f, std::min(1.0f, uvRect[0]));
        float v0 = std::max(0.0f, std::min(1.0f, uvRect[1]));
        float u1 = std::max(0.0f, std::min(1.0f, uvRect[2]));
        float v1 = std::max(0.0f, std::min(1.0f, uvRect[3]));
        if (u1 <= u0 || v1 <= v0) return false;

        int x0 = std::max(0, (int)std::floor(u0 * w));
        int y0 = std::max(0, (int)std::floor(v0 * h));
        int x1 = std::min((int)w, (int)std::ceil(u1 * w));
        int y1 = std::min((int)h, (int)std::ceil(v1 * h));
        cw = x1 - x0; ch = y1 - y0;
        if (cw <= 0 || ch <= 0) { cw = ch = 0; return false; }

        pixels.resize((size_t)cw * (size_t)ch);
        bool topLeft = (image->getOrigin() == osg::Image::TOP_LEFT);
        for (int y = 0; y < ch; ++y)
        {
            int displayY = y0 + y;
            int srcY = topLeft ? displayY : ((int)h - 1 - displayY);
            const uint8_t* src = rgba + ((size_t)srcY * w + (size_t)x0) * 4;
            uint8_t* dst = (uint8_t*)&pixels[(size_t)y * (size_t)cw];
            memcpy(dst, src, (size_t)cw * 4);
        }
        return true;
    }
}

struct GlyphInfo
{
    GlyphInfo() : supported(false), advance(0.0f) {}
    bool supported; float advance;  // advance at reference size 16px
};

struct TvgCore : public osg::Referenced
{
    TvgCore() : canvas(NULL), strokeWidth(1.0), startCap(0), endCap(0), join(0),
                dashOffset(0.0), miterLimit(4.0), blend(Drawer2D::SourceOver),
                width(0), height(0), usingImageData(false), glyphCacheSize(0)
    { transform.makeIdentity(); }

    ~TvgCore() { clipStack.clear(); delete canvas; }

    tvg::SwCanvas* canvas;
    std::vector<uint32_t> buffer;
    std::map<std::string, bool> fonts;
    std::vector<std::string> fontOrder;
    std::string defaultFont;
    std::vector<std::string> fallbackFonts;
    std::map<std::string, std::map<uint32_t, GlyphInfo> > glyphCache;
    size_t glyphCacheSize;
    std::vector<tvg::Scene*> clipStack;

    osg::Matrix3 transform;
    double strokeWidth, dashOffset, miterLimit;
    int startCap, endCap, join;
    Drawer2D::BlendMode blend;
    int width, height; bool usingImageData;
};

namespace
{
    struct DrawerThread : public OpenThreads::Thread
    {
        DrawerThread(Drawer2D* d, Drawer2D::DrawerCallback cb)
        : _drawer(d), _callback(cb), _running(true) {}

        virtual void run()
        {
            while (_drawer.valid() && _running)
            {
                _callback(_drawer.get());
                _running = false; microSleep(15000);
            }
            _drawer->setDrawingInThread(2);
        }

        virtual int cancel()
        {
            _running = false;
            return OpenThreads::Thread::cancel();
        }

    protected:
        osg::observer_ptr<Drawer2D> _drawer;
        Drawer2D::DrawerCallback _callback;
        bool _running;
    };

    static void ensureTvgInitialized(int threads)
    {
        static std::once_flag flag;
        std::call_once(flag, [threads]()
        {
            // 0 disables the internal worker threads and renders on the calling thread,
            // which is safer when many Drawer2D instances are used concurrently.
            tvg::Initializer::init(threads > 0 ? (uint32_t)threads : 0);
        });
    }

    static bool addPaintToTarget(TvgCore* core, tvg::Paint* paint)
    {
        if (!core || !core->canvas || !paint) return false;
        tvg::Result result = (!core->clipStack.empty())
                           ? core->clipStack.back()->add(paint) : core->canvas->add(paint);
        if (result != tvg::Result::Success)
        {
            OSG_WARN << "[Drawer2D] Failed to add paint to canvas" << std::endl;
            return false;
        }
        return true;
    }

    static void addPaint(TvgCore* core, tvg::Paint* paint)
    {
        if (!core || !core->canvas || !paint) return;
        paint->blend(toTvgBlend(core->blend));
        if (!addPaintToTarget(core, paint)) paint->unref();
    }

    static tvg::Shape* clonePath(tvg::Shape* src)
    {
        const tvg::PathCommand* cmds = NULL; uint32_t cmdsCnt = 0;
        const tvg::Point* pts = NULL; uint32_t ptsCnt = 0;
        if (src->path(&cmds, &cmdsCnt, &pts, &ptsCnt) != tvg::Result::Success) return NULL;

        tvg::Shape* shape = tvg::Shape::gen();
        shape->appendPath(cmds, cmdsCnt, pts, ptsCnt);
        return shape;
    }

    static tvg::Shape* buildPathShape(const std::vector<Drawer2D::PathData>& path)
    {
        tvg::Shape* shape = tvg::Shape::gen();
        if (!shape) return NULL;
        for (size_t i = 0; i < path.size(); ++i)
        {
            const Drawer2D::PathData& pd = path[i];
            if (pd.isCubic)
                shape->cubicTo(pd.control0[0], pd.control0[1], pd.control1[0], pd.control1[1],
                               pd.pos[0], pd.pos[1]);
            else if (pd.isMoving) shape->moveTo(pd.pos[0], pd.pos[1]);
            else shape->lineTo(pd.pos[0], pd.pos[1]);
        }
        return shape;
    }

    static void addImageFill(TvgCore* core, tvg::Shape* shape, const DrawerStyleData& sd)
    {
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        if (shape->bounds(&x, &y, &w, &h) != tvg::Result::Success || w < 0.01f || h < 0.01f)
        {
            shape->unref(); return;
        }

        uint32_t iw = 0, ih = 0; std::vector<uint32_t> storage;
        const uint8_t* rgba = getImageRGBA(sd.image.get(), iw, ih, storage);
        if (!rgba)
        {
            applyFill(shape, DrawerStyleData(sd.color, true)); addPaint(core, shape); return;
        }

        tvg::Picture* picture = tvg::Picture::gen();
        if (sd.extending != DrawerStyleData::PAD)
            OSG_WARN << "[Drawer2D] Image extend modes other than PAD are not supported" << std::endl;
        if (picture->load((const uint32_t*)rgba, iw, ih, tvg::ColorSpace::ABGR8888S, true)
            != tvg::Result::Success)
        {
            OSG_WARN << "[Drawer2D] Failed to create picture for image style" << std::endl;
            picture->unref(); shape->unref(); return;
        }

        picture->size((float)iw, (float)ih);
        // osg::Image pixels are usually bottom-up, so flip Y while placing the picture;
        // images explicitly marked TOP_LEFT keep their row order.
        bool topLeft = (sd.image.valid() && sd.image->getOrigin() == osg::Image::TOP_LEFT);
        osg::Matrix3 local = topLeft
            ? multiply3(scale3(w / (float)iw, h / (float)ih), translate3(x, y))
            : multiply3(scale3(w / (float)iw, -h / (float)ih), translate3(x, y + h));
        osg::Matrix3 matrix = multiply3(multiply3(local, sd.transform), core->transform);
        picture->transform(toTvgMatrix(matrix));

        tvg::Shape* clipper = clonePath(shape);
        if (clipper)
        {
            clipper->fillRule(tvg::FillRule::EvenOdd);
            // Picture takes its own reference; do NOT unref the clipper here or the
            // picture will keep a dangling pointer and rendering/teardown will crash.
            picture->clip(clipper);
        }
        shape->unref();
        addPaint(core, picture);
    }

    static void applyStrokeState(tvg::Shape* shape, TvgCore* core)
    {
        shape->strokeWidth((float)core->strokeWidth);
        shape->strokeCap(toTvgCap(core->startCap));
        shape->strokeJoin(toTvgJoin(core->join));
        shape->strokeMiterlimit((float)core->miterLimit);
        // TODO: ThorVG needs a dash pattern; Drawer2D does not expose one, so DASH_OFFSET
        // cannot be applied without inventing an API for the dash array.
    }

    static void finishShape(TvgCore* core, tvg::Shape* shape, const DrawerStyleData& sd, bool filled)
    {
        if (filled && sd.type == DrawerStyleData::IMAGE)
        {
            addImageFill(core, shape, sd); return;
        }

        shape->transform(toTvgMatrix(core->transform));
        if (filled)
        {
            if (!applyFill(shape, sd))
            { OSG_WARN << "[Drawer2D] Unsupported fill style: " << sd.type << std::endl; }
        }
        else
        {
            applyStrokeState(shape, core);
            if (!applyStroke(shape, sd))
            {
                OSG_WARN << "[Drawer2D] Image style is not supported for strokes" << std::endl;
                shape->strokeFill(colorByte(sd.color[0]), colorByte(sd.color[1]),
                                  colorByte(sd.color[2]), colorByte(sd.color[3]));
            }
        }
        addPaint(core, shape);
    }

    static std::string wideToUtf8(const std::wstring& w)
    {
        std::string out; out.reserve(w.size() * 3);
        struct Encoder
        {
            static void append(std::string& out, uint32_t cp)
            {
                if (cp <= 0x7F) out.push_back((char)cp);
                else if (cp <= 0x7FF)
                {
                    out.push_back((char)(0xC0 | (cp >> 6)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                }
                else if (cp <= 0xFFFF)
                {
                    out.push_back((char)(0xE0 | (cp >> 12)));
                    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                }
                else
                {
                    out.push_back((char)(0xF0 | (cp >> 18)));
                    out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (cp & 0x3F)));
                }
            }
        };

        if (sizeof(wchar_t) == 2)  // UTF-16 (Windows)
        {
            for (size_t i = 0; i < w.size(); ++i)
            {
                uint32_t cp = (uint16_t)w[i];
                if (cp >= 0xD800 && cp <= 0xDBFF && (i + 1) < w.size())
                {
                    uint32_t lo = (uint16_t)w[i + 1];
                    if (lo >= 0xDC00 && lo <= 0xDFFF)
                    { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); ++i; }
                }
                Encoder::append(out, cp);
            }
        }
        else  // UTF-32 (Linux/macOS)
        {
            for (size_t i = 0; i < w.size(); ++i)
                Encoder::append(out, (uint32_t)w[i]);
        }
        return out;
    }

    static int encodeUtf8(uint32_t cp, char out[5])
    {
        int len = 0;
        if (cp <= 0x7F) out[len++] = (char)cp;
        else if (cp <= 0x7FF)
        {
            out[len++] = (char)(0xC0 | (cp >> 6));
            out[len++] = (char)(0x80 | (cp & 0x3F));
        }
        else if (cp <= 0xFFFF)
        {
            out[len++] = (char)(0xE0 | (cp >> 12));
            out[len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[len++] = (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            out[len++] = (char)(0xF0 | (cp >> 18));
            out[len++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            out[len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[len++] = (char)(0x80 | (cp & 0x3F));
        }
        out[len] = '\0'; return len;
    }

    static bool decodeUtf8(const std::string& text, size_t pos, uint32_t& cp, size_t& next)
    {
        if (pos >= text.size()) return false;
        unsigned char c = (unsigned char)text[pos];
        if (c < 0x80) { cp = c; next = pos + 1; return true; }

        int extra = 0; uint32_t value = 0;
        if ((c & 0xE0) == 0xC0) { extra = 1; value = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; value = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; value = c & 0x07; }
        else { cp = 0xFFFD; next = pos + 1; return false; }
        if (pos + (size_t)extra >= text.size()) { cp = 0xFFFD; next = text.size(); return false; }

        for (int i = 1; i <= extra; ++i)
        {
            unsigned char cc = (unsigned char)text[pos + (size_t)i];
            if ((cc & 0xC0) != 0x80) { cp = 0xFFFD; next = pos + 1; return false; }
            value = (value << 6) | (uint32_t)(cc & 0x3F);
        }
        cp = value; next = pos + 1 + (size_t)extra; return true;
    }

    static std::string resolveFontName(TvgCore* core, const std::string& requested)
    {
        if (!core || core->fonts.empty()) return std::string();
        if (!requested.empty() && core->fonts.find(requested) != core->fonts.end())
            return requested;
        if (!core->defaultFont.empty() && core->fonts.find(core->defaultFont) != core->fonts.end())
            return core->defaultFont;
        if (!core->fontOrder.empty() && core->fonts.find(core->fontOrder.front()) != core->fonts.end())
            return core->fontOrder.front();
        return core->fonts.begin()->first;
    }

    static std::vector<std::string> getFontCandidates(TvgCore* core, const std::string& requested)
    {
        std::vector<std::string> result;
        std::string primary = resolveFontName(core, requested);
        if (!primary.empty()) result.push_back(primary);
        if (!core) return result;

        for (size_t i = 0; i < core->fallbackFonts.size(); ++i)
        {
            const std::string& name = core->fallbackFonts[i];
            if (name.empty() || name == primary) continue;
            if (core->fonts.find(name) == core->fonts.end()) continue;
            if (std::find(result.begin(), result.end(), name) == result.end())
                result.push_back(name);
        }
        return result;
    }

    static bool getGlyphInfo(TvgCore* core, const std::string& font, uint32_t cp, GlyphInfo& info)
    {
        info = GlyphInfo();
        if (!core || font.empty()) return false;
        if (cp == '\n' || cp == '\r' || cp == '\t')
        { info.supported = true; return true; }

        if (core->glyphCacheSize > 65536)
        { core->glyphCache.clear(); core->glyphCacheSize = 0; }
        std::map<uint32_t, GlyphInfo>& fontCache = core->glyphCache[font];
        std::map<uint32_t, GlyphInfo>::const_iterator itr = fontCache.find(cp);
        if (itr != fontCache.end()) { info = itr->second; return info.supported; }

        tvg::Text* text = tvg::Text::gen();
        if (text)
        {
            if (text->font(font.c_str()) == tvg::Result::Success)
            {
                text->size(16.0f * 72.0f / 96.0f);
                char utf8[5]; encodeUtf8(cp, utf8);
                tvg::GlyphMetrics gm;
                if (text->metrics(utf8, gm, NULL) == tvg::Result::Success)
                { info.supported = true; info.advance = gm.advance; }
            }
            text->unref();
        }
        fontCache[cp] = info; ++core->glyphCacheSize;
        return info.supported;
    }

    static std::string selectGlyphFont(TvgCore* core, const std::vector<std::string>& candidates,
                                       uint32_t cp)
    {
        if (candidates.empty()) return std::string();
        if (cp == '\n' || cp == '\r' || cp == '\t') return candidates[0];

        for (size_t i = 0; i < candidates.size(); ++i)
        {
            GlyphInfo info;
            if (getGlyphInfo(core, candidates[i], cp, info) && info.supported)
                return candidates[i];
        }
        return candidates[0];
    }

    static float glyphAdvance(TvgCore* core, const std::string& font, uint32_t cp, float size)
    {
        if (cp == '\n' || cp == '\r') return 0.0f;
        if (cp == '\t')
        {
            GlyphInfo space;
            if (getGlyphInfo(core, font, ' ', space))
                return space.advance * 4.0f * (size / 16.0f);
            return 0.0f;
        }
        GlyphInfo info;
        if (getGlyphInfo(core, font, cp, info) && info.supported)
            return info.advance * (size / 16.0f);
        return 0.0f;
    }

    static float computeTextAdvance(TvgCore* core, const std::string& utf8, float size,
                                    const std::string& fontName)
    {
        if (!core || core->fonts.empty() || utf8.empty() || size <= 0.0f) return 0.0f;
        std::vector<std::string> candidates = getFontCandidates(core, fontName);
        if (candidates.empty()) return 0.0f;

        float lineWidth = 0.0f, maxWidth = 0.0f;
        size_t pos = 0;
        while (pos < utf8.size())
        {
            uint32_t cp = 0; size_t next = pos + 1;
            decodeUtf8(utf8, pos, cp, next);
            if (next <= pos) next = pos + 1;
            if (cp == '\n' || cp == '\r')
            { maxWidth = std::max(maxWidth, lineWidth); lineWidth = 0.0f; }
            else
            {
                std::string font = selectGlyphFont(core, candidates, cp);
                lineWidth += glyphAdvance(core, font, cp, size);
            }
            pos = next;
        }
        return std::max(maxWidth, lineWidth);
    }

    static bool setupText(tvg::Text* text, TvgCore* core, float size,
                          const std::string& utf8, const std::string& fontName)
    {
        if (!text || !core || core->fonts.empty()) return false;
        std::string name = resolveFontName(core, fontName);
        if (name.empty() || text->font(name.c_str()) != tvg::Result::Success)
        {
            OSG_WARN << "[Drawer2D] Unable to use font: " << name << std::endl; return false;
        }
        // ThorVG interprets font size in points with 96 DPI, while Drawer2D callers
        // (and the previous Blend2D backend) specify the em size in pixels
        text->size(size * 72.0f / 96.0f);
        text->text(utf8.c_str()); return true;
    }

    static void addTextPaint(TvgCore* core, const osg::Vec2f& pos, float size,
                             const std::string& utf8, const std::string& fontName,
                             const DrawerStyleData& sd)
    {
        tvg::Text* text = tvg::Text::gen();
        if (!setupText(text, core, size, utf8, fontName)) { text->unref(); return; }

        float ascent = size;
        tvg::TextMetrics metrics;
        if (text->metrics(metrics) == tvg::Result::Success) ascent = metrics.ascent;

        if (!sd.filled)
        {
            // Outline only. ThorVG's outline color has no alpha, use paint opacity instead.
            text->outline((float)std::max(0.0, core->strokeWidth),
                          colorByte(sd.color[0]), colorByte(sd.color[1]), colorByte(sd.color[2]));
            text->opacity(colorByte(sd.color[3]));
        }
        else
        {
            if (sd.type == DrawerStyleData::IMAGE || sd.type == DrawerStyleData::LINEAR_GRADIENT ||
                sd.type == DrawerStyleData::RADIAL_GRADIENT)
            {
                // TODO: image patterns are not available for Text, and the gradient coordinate
                // space differs from the previous 2D backend. Fall back to solid color for now.
                if (sd.type != DrawerStyleData::IMAGE)
                    OSG_WARN << "[Drawer2D] Text gradient is not supported yet, using solid color" << std::endl;
            }
            text->fill(colorByte(sd.color[0]), colorByte(sd.color[1]), colorByte(sd.color[2]));
            text->opacity(colorByte(sd.color[3]));
        }

        // ThorVG positions text with its top-left corner, while osgVerse callers use the baseline
        osg::Matrix3 local = translate3(pos[0], pos[1] - ascent);
        text->transform(toTvgMatrix(multiply3(local, core->transform)));
        addPaint(core, text);
    }

    static void addTextPaintFallback(TvgCore* core, const osg::Vec2f& pos, float size,
                                     const std::string& utf8, const std::string& fontName,
                                     const DrawerStyleData& sd)
    {
        if (!core || core->fonts.empty() || utf8.empty()) return;
        std::vector<std::string> candidates = getFontCandidates(core, fontName);
        if (candidates.empty()) return;
        const std::string primary = candidates[0];

        // Keep the original single-paint path when no usable fallback exists or when the
        // text contains explicit line breaks (ThorVG handles those inside one Text node).
        if (candidates.size() <= 1 || utf8.find('\n') != std::string::npos ||
            utf8.find('\r') != std::string::npos)
        {
            addTextPaint(core, pos, size, utf8, primary, sd); return;
        }

        float cursorX = pos[0];
        std::string runFont; size_t runStart = 0; float runAdvance = 0.0f;
        size_t index = 0;
        while (index < utf8.size())
        {
            uint32_t cp = 0; size_t next = index + 1;
            decodeUtf8(utf8, index, cp, next);
            if (next <= index) next = index + 1;

            std::string font = selectGlyphFont(core, candidates, cp);
            if (font != runFont)
            {
                if (!runFont.empty())
                {
                    addTextPaint(core, osg::Vec2f(cursorX, pos[1]), size,
                                 utf8.substr(runStart, index - runStart), runFont, sd);
                    cursorX += runAdvance;
                }
                runFont = font; runStart = index; runAdvance = 0.0f;
            }
            runAdvance += glyphAdvance(core, runFont, cp, size);
            index = next;
        }
        if (!runFont.empty() && runStart < utf8.size())
        {
            addTextPaint(core, osg::Vec2f(cursorX, pos[1]), size,
                         utf8.substr(runStart), runFont, sd);
        }
    }

    static osg::Vec4 computeTextBBox(TvgCore* core, const std::string& utf8, float size,
                                     const std::string& fontName, bool wideStyle)
    {
        if (!core || core->fonts.empty()) return osg::Vec4();
        tvg::Text* text = tvg::Text::gen();
        if (!setupText(text, core, size, utf8, fontName)) { text->unref(); return osg::Vec4(); }

        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        tvg::TextMetrics metrics;
        bool valid = (text->bounds(&x, &y, &w, &h) == tvg::Result::Success);
        float ascent = size, descent = 0.0f, lineGap = 0.0f;
        if (text->metrics(metrics) == tvg::Result::Success)
        { ascent = metrics.ascent; descent = std::fabs(metrics.descent); lineGap = metrics.linegap; }
        text->unref();
        if (!valid) return osg::Vec4();

        // Keep the previous Blend2D conventions so existing callers do not need changes:
        // x is the left bearing, y is the descent (positive), and the box height is
        // one em plus line gap instead of the tight glyph height.
        if (wideStyle) return osg::Vec4(x, 0.0f, w + ascent, lineGap + size);
        else return osg::Vec4(x, descent, w, lineGap + size);
    }
}

Drawer2D::Drawer2D() : _drawingInThread(0), _drawing(false)
{ _tvgData = new TvgCore; _thread = NULL; }

Drawer2D::Drawer2D(const Drawer2D& img, const osg::CopyOp& op)
:   osg::Image(img, op), _tvgData(img._tvgData), _thread(img._thread),
    _drawingInThread(img._drawingInThread), _drawing(img._drawing)
{}

Drawer2D::Drawer2D(const osg::Image& img, const osg::CopyOp& op)
:   osg::Image(img, op), _drawingInThread(0), _drawing(false)
{ _tvgData = new TvgCore; _thread = NULL; }

void Drawer2D::setDrawingInThread(int b)
{
    OpenThreads::ScopedLock<OpenThreads::Mutex> lock(_mutex);
    _drawingInThread = b;  // 0: not drawing, 1: before draw, 2: after draw
}

bool Drawer2D::testDrawingInThread(int b)
{
    OpenThreads::ScopedLock<OpenThreads::Mutex> lock(_mutex);
    return (_drawingInThread == b) || (_drawingInThread <= 0);
}

bool Drawer2D::startInThread(DrawerCallback cb, bool useCurrentPixels)
{
    bool started = start(useCurrentPixels, 0);
    if (started)
    {
        destroyDrawingThread();
        _thread = new DrawerThread(this, cb);
        setDrawingInThread(1); _thread->start();
    }
    return started;
}

void Drawer2D::destroyDrawingThread()
{
    setDrawingInThread(0);
    if (_thread != NULL)
    {
        _thread->cancel(); _thread->join();
        delete _thread; _thread = NULL;
    }
}

bool Drawer2D::start(bool useCurrentPixels, int threads)
{
    if (!testDrawingInThread(0) || _drawing) return false;

    int w = 1024; if (s() > 1) w = s();
    int h = 1024; if (t() > 1) h = t();
    if (!_tvgData) _tvgData = new TvgCore;
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());

    core->width = w; core->height = h;
    core->buffer.clear(); core->usingImageData = false;
    core->clipStack.clear();

    bool useImage = useCurrentPixels && getDataType() == GL_UNSIGNED_BYTE &&
                    getPixelFormat() == GL_RGBA && data() != NULL;
    uint32_t* target = NULL;
    if (useImage) target = reinterpret_cast<uint32_t*>(data());
    else if (useCurrentPixels)
    {
        core->buffer.resize((size_t)w * h, 0);
        uint8_t* dst = (uint8_t*)core->buffer.data();
        const uint8_t* src = data();
        if (src && getDataType() == GL_UNSIGNED_BYTE)
        {
            size_t count = (size_t)w * h;
            if (getPixelFormat() == GL_RGB)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    dst[i * 4 + 0] = src[i * 3 + 0]; dst[i * 4 + 1] = src[i * 3 + 1];
                    dst[i * 4 + 2] = src[i * 3 + 2]; dst[i * 4 + 3] = 255;
                }
            }
            else if (getPixelFormat() == GL_LUMINANCE ||
                     getPixelFormat() == GL_ALPHA || getPixelFormat() == GL_RED)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    dst[i * 4 + 0] = dst[i * 4 + 1] = dst[i * 4 + 2] = 255;
                    dst[i * 4 + 3] = src[i];
                }
            }
            else OSG_WARN << "[Drawer2D] Unable to reuse current pixels" << std::endl;
        }
        target = core->buffer.data(); core->usingImageData = false;
    }
    else
    {
        core->buffer.assign((size_t)w * h, 0);  // transparent black, same as context->clearAll()
        target = core->buffer.data(); core->usingImageData = false;
    }
    if (!target) { OSG_WARN << "[Drawer2D] Failed to allocate target buffer" << std::endl; return false; }

    ensureTvgInitialized(threads);
    core->canvas = tvg::SwCanvas::gen();
    if (!core->canvas || core->canvas->target(target, (uint32_t)w, (uint32_t)w, (uint32_t)h,
        tvg::ColorSpace::ABGR8888S) != tvg::Result::Success)
    {
        OSG_WARN << "[Drawer2D] Failed to create ThorVG canvas" << std::endl;
        delete core->canvas; core->canvas = NULL; return false;
    }
    core->usingImageData = useImage;
    core->canvas->viewport(0, 0, w, h);

    core->transform.makeIdentity();
    core->strokeWidth = 1.0; core->startCap = core->endCap = 0; core->join = 0;
    core->dashOffset = 0.0; core->miterLimit = 4.0; core->blend = SourceOver;
    _drawing = true; return true;
}

bool Drawer2D::finish()
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!testDrawingInThread(2)) return false;
    else if (_thread != NULL) destroyDrawingThread();

    bool rendered = false; _drawing = false;
    if (core && core->canvas)
    {
        tvg::Result result = core->canvas->update();
        if (result == tvg::Result::Success) result = core->canvas->draw();
        if (result != tvg::Result::Success)
            OSG_WARN << "[Drawer2D] ThorVG rendering failed: " << (int)result << std::endl;
        core->canvas->sync();
        int w = core->width, h = core->height;

        if (core->usingImageData)
        {
            dirty(); rendered = true;  // rendered directly into the image pixels
        }
        else if (!core->buffer.empty())
        {
            const uint8_t* src = (const uint8_t*)core->buffer.data();
            size_t count = (size_t)w * h;
            if (_pixelFormat == GL_RGB)
            {
                if (s() != w || t() != h) allocateImage(w, h, 1, GL_RGB, GL_UNSIGNED_BYTE);
                uint8_t* dst = data();
                for (size_t i = 0; i < count; ++i)
                {
                    dst[i * 3 + 0] = src[i * 4 + 0]; dst[i * 3 + 1] = src[i * 4 + 1];
                    dst[i * 3 + 2] = src[i * 4 + 2];
                }
            }
            else if (_pixelFormat == GL_LUMINANCE || _pixelFormat == GL_ALPHA || _pixelFormat == GL_RED)
            {
                if (s() != w || t() != h) allocateImage(w, h, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE);
                uint8_t* dst = data();
                for (size_t i = 0; i < count; ++i) dst[i] = src[i * 4 + 3];
            }
            else
            {
                if (_pixelFormat != GL_RGBA || s() != w || t() != h)
                    allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
                memcpy(data(), src, count * 4);
            }
            dirty(); rendered = true;
        }

        core->clipStack.clear();
        delete core->canvas; core->canvas = NULL;
    }
    return rendered;
}

bool Drawer2D::loadFont(const std::string& name, const std::string& file)
{
    std::ifstream fin(file.c_str(), std::ios::in | std::ios::binary);
    if (!fin)
    { OSG_WARN << "[Drawer2D] Unable to read font file: " << file << std::endl; return false; }

    std::string mime = "ttf";
    std::string ext;
    size_t dot = file.find_last_of('.');
    if (dot != std::string::npos)
    {
        ext = file.substr(dot + 1);
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        if (ext == "otf") mime = "otf";
    }

    std::string buffer((std::istreambuf_iterator<char>(fin)),
                       std::istreambuf_iterator<char>());
    if (buffer.empty())
    { OSG_WARN << "[Drawer2D] Unable to read font file: " << file << std::endl; return false; }
    return loadFontData(name, buffer.data(), buffer.size(), mime);
}

bool Drawer2D::loadFont(const std::string& name, std::istream& fin)
{
    std::string buffer((std::istreambuf_iterator<char>(fin)),
                       std::istreambuf_iterator<char>());
    if (buffer.empty())
    { OSG_WARN << "[Drawer2D] Unable to read font stream: " << name << std::endl; return false; }
    return loadFontData(name, buffer.data(), buffer.size(), "ttf");
}

bool Drawer2D::loadFontData(const std::string& name, const char* data, size_t size,
                            const std::string& mimeType)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || name.empty() || !data || size == 0 || size > 0xFFFFFFFFu) return false;

    std::string mime = mimeType.empty() ? "ttf" : mimeType;
    tvg::Result r = tvg::Text::load(name.c_str(), data, (uint32_t)size, mime.c_str(), true);
    if (r != tvg::Result::Success)
    {
        OSG_WARN << "[Drawer2D] Unable to load font: " << name << " (result: " << (int)r << ")" << std::endl;
        return false;
    }

    bool isNew = (core->fonts.find(name) == core->fonts.end());
    core->fonts[name] = true;
    if (isNew) core->fontOrder.push_back(name);
    if (core->defaultFont.empty()) core->defaultFont = name;
    return true;
}

bool Drawer2D::hasFont(const std::string& name) const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    return core && core->fonts.find(name) != core->fonts.end();
}

std::vector<std::string> Drawer2D::getFontNames() const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core) return std::vector<std::string>();
    return core->fontOrder;
}

bool Drawer2D::setDefaultFont(const std::string& name)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core) return false;
    if (name.empty()) { core->defaultFont.clear(); return true; }
    if (core->fonts.find(name) == core->fonts.end()) return false;
    core->defaultFont = name; return true;
}

std::string Drawer2D::getDefaultFont() const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    return core ? core->defaultFont : std::string();
}

void Drawer2D::setFontFallbacks(const std::vector<std::string>& names)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core) return;
    core->fallbackFonts.clear();
    for (size_t i = 0; i < names.size(); ++i)
    {
        const std::string& name = names[i];
        if (name.empty()) continue;
        if (std::find(core->fallbackFonts.begin(), core->fallbackFonts.end(), name)
            == core->fallbackFonts.end())
            core->fallbackFonts.push_back(name);
    }
}

void Drawer2D::addFontFallback(const std::string& name)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || name.empty()) return;
    if (std::find(core->fallbackFonts.begin(), core->fallbackFonts.end(), name)
        == core->fallbackFonts.end())
        core->fallbackFonts.push_back(name);
}

std::vector<std::string> Drawer2D::getFontFallbacks() const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    return core ? core->fallbackFonts : std::vector<std::string>();
}

bool Drawer2D::getUtf8TextMetrics(const std::string& text, float size,
                                  const std::string& font, TextMetrics* metrics)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || core->fonts.empty() || size <= 0.0f) return false;
    std::string name = resolveFontName(core, font);
    if (name.empty()) return false;

    tvg::Text* t = tvg::Text::gen();
    if (!t) return false;
    if (!setupText(t, core, size, text, name)) { t->unref(); return false; }
    tvg::TextMetrics tm;
    bool ok = (t->metrics(tm) == tvg::Result::Success);
    t->unref();
    if (!ok) return false;
    if (metrics)
    {
        metrics->ascent = tm.ascent; metrics->descent = tm.descent;
        metrics->lineGap = tm.linegap; metrics->lineAdvance = tm.advance;
    }
    return true;
}

float Drawer2D::getUtf8TextAdvance(const std::string& text, float size,
                                   const std::string& font)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || core->fonts.empty() || size <= 0.0f) return 0.0f;
    return computeTextAdvance(core, text, size, font);
}

void Drawer2D::drawText(const osg::Vec2f pos, float size, const std::wstring& text,
                        const std::string& fontName, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;
    if (core->fonts.empty())
    { OSG_WARN << "[Drawer2D] Unable to draw text without any font" << std::endl; return; }
    addTextPaintFallback(core, pos, size, wideToUtf8(text), fontName, sd);
}

void Drawer2D::drawUtf8Text(const osg::Vec2f pos, float size, const std::string& text,
                            const std::string& fontName, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;
    if (core->fonts.empty())
    { OSG_WARN << "[Drawer2D] Unable to draw text without any font" << std::endl; return; }
    addTextPaintFallback(core, pos, size, text, fontName, sd);
}

osg::Vec4 Drawer2D::getTextBoundingBox(const std::wstring& text, float size, const std::string& fontName)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return osg::Vec4();
    return computeTextBBox(core, wideToUtf8(text), size, fontName, true);
}

osg::Vec4 Drawer2D::getUtf8TextBoundingBox(const std::string& text, float size, const std::string& fontName)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return osg::Vec4();
    return computeTextBBox(core, text, size, fontName, false);
}

void Drawer2D::drawLine(const osg::Vec2f p0, const osg::Vec2f p1, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    tvg::Shape* shape = tvg::Shape::gen();
    shape->moveTo(p0[0], p0[1]); shape->lineTo(p1[0], p1[1]);
    finishShape(core, shape, sd, false);  // a single line is always stroked
}

void Drawer2D::drawPolyline(const std::vector<osg::Vec2f>& points,
                            bool closed, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;
    if (points.size() < 2)
    { OSG_WARN << "[Drawer2D] Too few points for drawing polyline" << std::endl; return; }

    bool close = closed && points.size() > 2;
    tvg::Shape* shape = tvg::Shape::gen();
    shape->moveTo(points[0][0], points[0][1]);
    for (size_t i = 1; i < points.size(); ++i) shape->lineTo(points[i][0], points[i][1]);
    if (close) shape->close();
    finishShape(core, shape, sd, sd.filled && close);
}

void Drawer2D::drawCircle(const osg::Vec2f pos, float r1, float r2, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    float ry = (r2 > 0.0f) ? r2 : r1;
    tvg::Shape* shape = tvg::Shape::gen();
    shape->appendCircle(pos[0], pos[1], r1, ry);
    finishShape(core, shape, sd, sd.filled);
}

void Drawer2D::drawArc(const osg::Vec2f pos, float r1, float r2, float start, float sweep,
                       int asChordOrPie, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    float rx = r1, ry = (r2 > 0.0f) ? r2 : r1;
    float a0 = start * (PI / 180.0f), a1 = (start + sweep) * (PI / 180.0f);
    float cx = pos[0], cy = pos[1];
    tvg::Shape* shape = tvg::Shape::gen();
    shape->moveTo(cx + rx * std::cos(a0), cy + ry * std::sin(a0));

    int segments = (int)std::ceil(std::fabs(sweep) / 90.0f);
    if (segments < 1) segments = 1;
    float da = (a1 - a0) / segments;
    float k = 4.0f / 3.0f * std::tan(da / 4.0f);
    for (int i = 0; i < segments; ++i)
    {
        float s = a0 + da * i, e = s + da;
        float cs = std::cos(s), ss = std::sin(s), ce = std::cos(e), se = std::sin(e);
        float c1x = cx + rx * (cs - k * ss), c1y = cy + ry * (ss + k * cs);
        float c2x = cx + rx * (ce + k * se), c2y = cy + ry * (se - k * ce);
        float ex = cx + rx * ce, ey = cy + ry * se;
        shape->cubicTo(c1x, c1y, c2x, c2y, ex, ey);
    }

    if (asChordOrPie == 2)
    { shape->lineTo(cx, cy); shape->close(); }
    else if (asChordOrPie == 1 || sd.filled)
        shape->close();
    finishShape(core, shape, sd, sd.filled);
}

void Drawer2D::drawRectangle(const osg::Vec4f r, float rx, float ry, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    tvg::Shape* shape = tvg::Shape::gen();
    shape->appendRect(r[0], r[1], r[2], r[3], rx, ry);
    finishShape(core, shape, sd, sd.filled);
}

void Drawer2D::drawPolygon(const std::vector<std::vector<osg::Vec2f>>& polygon, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    tvg::Shape* shape = tvg::Shape::gen();
    for (size_t i = 0; i < polygon.size(); ++i)
    {
        const std::vector<osg::Vec2f>& ring = polygon[i];
        if (ring.size() < 3) continue;
        shape->moveTo(ring[0][0], ring[0][1]);
        for (size_t j = 1; j < ring.size(); ++j) shape->lineTo(ring[j][0], ring[j][1]);
        shape->close();
    }
    shape->fillRule(tvg::FillRule::EvenOdd);
    finishShape(core, shape, sd, sd.filled);
}

void Drawer2D::drawPath(const std::vector<PathData>& path, const StyleData& sd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;
    if (path.size() < 2)
    { OSG_WARN << "[Drawer2D] Too few points for drawing path" << std::endl; return; }

    tvg::Shape* shape = buildPathShape(path);
    if (!shape)
    { OSG_WARN << "[Drawer2D] Failed to build path shape" << std::endl; return; }
    finishShape(core, shape, sd, sd.filled);
}

bool Drawer2D::pushClipRect(const osg::Vec4f& rect)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return false;
    if (core->clipStack.size() >= 64)
    { OSG_WARN << "[Drawer2D] Too many nested clips" << std::endl; return false; }
    if (rect[2] <= 0.0f || rect[3] <= 0.0f)
    { OSG_WARN << "[Drawer2D] Invalid clip rectangle" << std::endl; return false; }

    tvg::Shape* clipper = tvg::Shape::gen();
    if (!clipper) return false;
    clipper->appendRect(rect[0], rect[1], rect[2], rect[3]);
    clipper->transform(toTvgMatrix(core->transform));

    tvg::Scene* scene = tvg::Scene::gen();
    if (!scene || scene->clip(clipper) != tvg::Result::Success)
    {
        OSG_WARN << "[Drawer2D] Failed to create clip scene" << std::endl;
        if (scene) scene->unref();
        clipper->unref(); return false;
    }
    scene->blend(tvg::BlendMethod::Normal);
    if (!addPaintToTarget(core, scene))
    { scene->unref(); return false; }
    core->clipStack.push_back(scene);
    return true;
}

bool Drawer2D::pushClipPath(const std::vector<PathData>& path, bool evenOdd)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return false;
    if (core->clipStack.size() >= 64)
    { OSG_WARN << "[Drawer2D] Too many nested clips" << std::endl; return false; }
    if (path.size() < 2) return false;

    tvg::Shape* clipper = buildPathShape(path);
    if (!clipper) return false;
    clipper->fillRule(evenOdd ? tvg::FillRule::EvenOdd : tvg::FillRule::NonZero);
    clipper->transform(toTvgMatrix(core->transform));

    tvg::Scene* scene = tvg::Scene::gen();
    if (!scene || scene->clip(clipper) != tvg::Result::Success)
    {
        OSG_WARN << "[Drawer2D] Failed to create clip scene" << std::endl;
        if (scene) scene->unref();
        clipper->unref(); return false;
    }
    scene->blend(tvg::BlendMethod::Normal);
    if (!addPaintToTarget(core, scene))
    { scene->unref(); return false; }
    core->clipStack.push_back(scene);
    return true;
}

void Drawer2D::popClip()
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;
    if (core->clipStack.empty())
    { OSG_WARN << "[Drawer2D] Pop clip without matching push" << std::endl; return; }
    core->clipStack.pop_back();
}

int Drawer2D::getClipDepth() const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    return core ? (int)core->clipStack.size() : 0;
}

bool Drawer2D::drawImage(const osg::Image* image, const osg::Vec4f& rect,
                         const osg::Vec4f& uvRect, float opacity)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return false;
    if (!image || rect[2] <= 0.0f || rect[3] <= 0.0f || opacity <= 0.0f) return false;

    std::vector<uint32_t> pixels; int cw = 0, ch = 0;
    if (!getImageRGBATopDown(image, uvRect, pixels, cw, ch)) return false;

    tvg::Picture* picture = tvg::Picture::gen();
    if (!picture) return false;
    if (picture->load(&pixels[0], (uint32_t)cw, (uint32_t)ch,
                      tvg::ColorSpace::ABGR8888S, true) != tvg::Result::Success)
    {
        OSG_WARN << "[Drawer2D] Failed to create picture for drawImage" << std::endl;
        picture->unref(); return false;
    }

    picture->size((float)cw, (float)ch);
    osg::Matrix3 local = multiply3(scale3(rect[2] / (float)cw, rect[3] / (float)ch),
                                   translate3(rect[0], rect[1]));
    picture->transform(toTvgMatrix(multiply3(local, core->transform)));
    if (opacity < 1.0f) picture->opacity(colorByte(opacity));
    addPaint(core, picture);
    return true;
}

bool Drawer2D::drawSvg(const std::string& svgData, const osg::Vec4f& rect, float opacity)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return false;
    if (svgData.empty() || opacity <= 0.0f || svgData.size() > 0xFFFFFFFFu) return false;

    tvg::Picture* picture = tvg::Picture::gen();
    if (!picture) return false;
    if (picture->load(svgData.data(), (uint32_t)svgData.size(), "svg", NULL, true)
        != tvg::Result::Success)
    {
        OSG_WARN << "[Drawer2D] Failed to load SVG data" << std::endl;
        picture->unref(); return false;
    }

    float iw = 0.0f, ih = 0.0f;
    if (picture->size(&iw, &ih) != tvg::Result::Success || iw <= 0.0f || ih <= 0.0f)
    {
        OSG_WARN << "[Drawer2D] Invalid SVG intrinsic size" << std::endl;
        picture->unref(); return false;
    }
    float dw = rect[2] > 0.0f ? rect[2] : iw;
    float dh = rect[3] > 0.0f ? rect[3] : ih;
    if (dw <= 0.0f || dh <= 0.0f) { picture->unref(); return false; }

    osg::Matrix3 local = multiply3(scale3(dw / iw, dh / ih), translate3(rect[0], rect[1]));
    picture->transform(toTvgMatrix(multiply3(local, core->transform)));
    if (opacity < 1.0f) picture->opacity(colorByte(opacity));
    addPaint(core, picture);
    return true;
}

void Drawer2D::setStrokeOption(StrokeOption opt, double v)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    switch (opt)
    {
    case WIDTH: core->strokeWidth = v; break;
    case COLOR:  // NOTE: kept for compatibility, shapes/text keep using the style color
        break;
    case START_CAP: core->startCap = (int)v; break;
    case END_CAP: core->endCap = (int)v; break;
    case JOIN: core->join = (int)v; break;
    case DASH_OFFSET: core->dashOffset = v; break;  // TODO: needs a dash pattern API
    case AUTO_JOIN_LIMIT: core->miterLimit = v; break;
    default: OSG_WARN << "[Drawer2D] Unsupported stroke option: " << opt << std::endl; break;
    }
}

double Drawer2D::getStrokeOption(StrokeOption opt) const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return -1.0;

    switch (opt)
    {
    case WIDTH: return core->strokeWidth;
    case JOIN: return (double)core->join;
    case DASH_OFFSET: return core->dashOffset;
    case AUTO_JOIN_LIMIT: return core->miterLimit;
    default: OSG_WARN << "[Drawer2D] Unsupported stroke option: " << opt << std::endl; break;
    }
    return -1.0;
}

void Drawer2D::translate(const osg::Vec2& pos, bool postMult)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    osg::Matrix3 m = translate3(pos[0], pos[1]);
    if (postMult) core->transform = multiply3(core->transform, m);
    else core->transform = multiply3(m, core->transform);
}

void Drawer2D::scale(const osg::Vec2& scale, bool postMult)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    osg::Matrix3 m = scale3(scale[0], scale[1]);
    if (postMult) core->transform = multiply3(core->transform, m);
    else core->transform = multiply3(m, core->transform);
}

void Drawer2D::rotate(float angle, bool postMult)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    osg::Matrix3 m = rotate3(angle);
    if (postMult) core->transform = multiply3(core->transform, m);
    else core->transform = multiply3(m, core->transform);
}

void Drawer2D::setTransform(const osg::Matrix3& transform)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (core && core->canvas && _drawing) core->transform = transform;
}

osg::Matrix3 Drawer2D::getTransform() const
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (core && core->canvas && _drawing) return core->transform;
    return identity3();
}

void Drawer2D::clear(const osg::Vec4f& r)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    // The previous backend's clear erased what was already drawn; drop the pending ThorVG paints.
    core->clipStack.clear();
    core->canvas->remove();
    uint32_t* target = core->usingImageData ? reinterpret_cast<uint32_t*>(data())
                                            : core->buffer.data();
    if (!target) return;

    int w = core->width, h = core->height;
    if (r[2] > 0.0f && r[3] > 0.0f)
    {
        int x0 = std::max(0, (int)r[0]), y0 = std::max(0, (int)r[1]);
        int x1 = std::min(w, (int)(r[0] + r[2])), y1 = std::min(h, (int)(r[1] + r[3]));
        for (int y = y0; y < y1; ++y)
            memset(target + (size_t)y * w + x0, 0, (size_t)(x1 - x0) * 4);
    }
    else
        memset(target, 0, (size_t)w * h * 4);
}

void Drawer2D::fillBackground(const osg::Vec4f& c)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;
    if (c[3] <= 0.0f) return;  // fully transparent, nothing to blend

    tvg::Shape* shape = tvg::Shape::gen();
    shape->appendRect(0.0f, 0.0f, (float)core->width, (float)core->height);
    shape->fill(colorByte(c[0]), colorByte(c[1]), colorByte(c[2]), colorByte(c[3]));
    addPaint(core, shape);
}

void Drawer2D::setBlendOperator(BlendMode value)
{
    TvgCore* core = static_cast<TvgCore*>(_tvgData.get());
    if (!core || !core->canvas || !_drawing) return;

    core->blend = value;
    if (!isSupportedBlend(value))
        OSG_WARN << "[Drawer2D] Blend mode " << (int)value
                 << " is not supported by ThorVG, falling back to SourceOver" << std::endl;
}
