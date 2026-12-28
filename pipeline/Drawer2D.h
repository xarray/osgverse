#ifndef MANA_PP_DRAWER2D_HPP
#define MANA_PP_DRAWER2D_HPP

#include <osg/Version>
#include <osg/Image>
#include <osg/Texture2D>
#include <functional>
#include <istream>
#include <map>
#include <string>
#include <vector>

namespace osgVerse
{
    struct DrawerStyleData
    {
        enum ExtendMode { PAD = 0, REPEAT, MIRROR, PAD_REPEAT, PAD_MIRROR,
                          REPEAT_PAD, REPEAT_MIRROR, MIRROR_PAD, MIRROR_REPEAT };
        enum Type { COLOR, IMAGE, LINEAR_GRADIENT, RADIAL_GRADIENT };

        DrawerStyleData(const osg::Vec4f& c = osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f), bool f = false)
        : color(c), filled(f), extending(PAD), type(COLOR) { transform.makeIdentity(); }

        DrawerStyleData(osg::Image* im, ExtendMode e = PAD)
        : image(im), filled(true), extending(e), type(IMAGE) { transform.makeIdentity(); }

        DrawerStyleData(const osg::Vec2f& s, const osg::Vec2f& e,
                        const std::map<float, osg::Vec4f>& stops, bool f = false)
        : gradientStops(stops), filled(f), extending(PAD), type(LINEAR_GRADIENT)
        { gradient.set(s[0], s[1], e[0], e[1]); transform.makeIdentity(); }

        DrawerStyleData(const osg::Vec2f& s, float r0, const osg::Vec2f& e, float r1,
                    const std::map<float, osg::Vec4f>& stops, bool f = false)
        : gradientStops(stops), filled(f), extending(PAD), type(RADIAL_GRADIENT)
        { gradient.set(s[0], s[1], e[0], e[1]); gradient2.set(r0, r1, 0.0f, 0.0f); transform.makeIdentity(); }

        osg::ref_ptr<osg::Image> image;
        std::map<float, osg::Vec4f> gradientStops;
        osg::Vec4f color, gradient, gradient2;
        osg::Matrix3 transform; bool filled;
        ExtendMode extending; Type type;
    };

    class Drawer2D : public osg::Image
    {
    public:
        using StyleData = DrawerStyleData;
        typedef std::function<void(Drawer2D*)> DrawerCallback;

        Drawer2D();
        Drawer2D(const Drawer2D& img, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        Drawer2D(const osg::Image& img, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        META_Object(osgVerse, Drawer2D);

        /** Initialize the image as usual, and start as a drawer here */
        bool start(bool useCurrentPixels, int helpThreads = 0);

        /** Initialize the image and draw elements in thread, will automatically finish the work */
        bool startInThread(DrawerCallback cb, bool useCurrentPixels);

        /** Finish drawing work and copy back to the image itself */
        bool finish();

        /**
         * Font management:
         * - loadFont()/loadFontData() register an SFNT font in this drawer; the first
         *   loaded font becomes the default unless setDefaultFont() is called.
         * - Fallback fonts are tried per UTF-8 codepoint when the primary font has no
         *   glyph for it. Missing glyphs in the primary font are kept as-is when no
         *   fallback declares coverage. Fallback runs are positioned by cached glyph
         *   advances, so kerning/shaping across a font switch is approximate.
         * - ThorVG caches fonts process-wide by name, so loading the same name again
         *   reuses the existing font data instead of duplicating it; fonts are not
         *   unloaded individually (ThorVG releases them at process shutdown).
         */
        bool loadFont(const std::string& name, const std::string& file);
        bool loadFont(const std::string& name, std::istream& fin);
        bool loadFontData(const std::string& name, const char* data, size_t size,
                          const std::string& mimeType = "ttf");
        bool hasFont(const std::string& name) const;
        std::vector<std::string> getFontNames() const;
        bool setDefaultFont(const std::string& name);
        std::string getDefaultFont() const;
        void setFontFallbacks(const std::vector<std::string>& names);
        void addFontFallback(const std::string& name);
        std::vector<std::string> getFontFallbacks() const;

        struct TextMetrics
        {
            TextMetrics() : ascent(0.0f), descent(0.0f), lineGap(0.0f), lineAdvance(0.0f) {}
            float ascent, descent, lineGap, lineAdvance;
        };
        bool getUtf8TextMetrics(const std::string& text, float size,
                                const std::string& font = std::string(),
                                TextMetrics* metrics = NULL);
        float getUtf8TextAdvance(const std::string& text, float size,
                                 const std::string& font = std::string());

        void drawText(const osg::Vec2f pos, float size, const std::wstring& text,
                      const std::string& font = std::string(), const StyleData& sd = StyleData());
        void drawUtf8Text(const osg::Vec2f pos, float size, const std::string& text,
                          const std::string& font = std::string(), const StyleData& sd = StyleData());
        osg::Vec4 getTextBoundingBox(const std::wstring& text, float size, const std::string& font = std::string());
        osg::Vec4 getUtf8TextBoundingBox(const std::string& text, float size, const std::string& font = std::string());

        void drawLine(const osg::Vec2f pos0, const osg::Vec2f pos1,
                      const StyleData& sd = StyleData());
        void drawPolyline(const std::vector<osg::Vec2f>& points, bool closed,
                          const StyleData& sd = StyleData());
        void drawCircle(const osg::Vec2f pos0, float r1, float r2 = 0.0f,
                        const StyleData& sd = StyleData());
        void drawArc(const osg::Vec2f pos0, float r1, float r2, float start, float sweep,
                     int asChordOrPie = 0, const StyleData& sd = StyleData());
        void drawRectangle(const osg::Vec4f rect, float rx = 0.0f, float ry = 0.0f,
                           const StyleData& sd = StyleData());
        void drawPolygon(const std::vector<std::vector<osg::Vec2f>>& polygon, const StyleData& sd = StyleData());

        struct PathData
        {
            PathData(const osg::Vec2& pt, bool onlyMove)
                : pos(pt), isMoving(onlyMove), isCubic(false) {}
            PathData(const osg::Vec2& pt, const osg::Vec2& c0, const osg::Vec2& c1)
                : pos(pt), control0(c0), control1(c1), isMoving(false), isCubic(true) {}

            osg::Vec2 pos, control0, control1;
            bool isMoving, isCubic;
        };
        void drawPath(const std::vector<PathData>& path, const StyleData& sd = StyleData());

        /** Clip stack in current user space; each push starts a clipped sub-scene. */
        bool pushClipRect(const osg::Vec4f& rect);
        bool pushClipPath(const std::vector<PathData>& path, bool evenOdd = false);
        void popClip();
        int getClipDepth() const;

        /** Draw an osg::Image or an in-memory SVG into rect (x, y, w, h).
         *  uvRect = (u0, v0, u1, v1) in normalized top-left image coordinates.
         *  SVG external resources are not resolved by default. */
        bool drawImage(const osg::Image* image, const osg::Vec4f& rect,
                       const osg::Vec4f& uvRect = osg::Vec4f(0.0f, 0.0f, 1.0f, 1.0f),
                       float opacity = 1.0f);
        bool drawSvg(const std::string& svgData, const osg::Vec4f& rect,
                     float opacity = 1.0f);

        enum StrokeOption
        {
            WIDTH, COLOR,  // color can be set as 0xFF0000FF, ...
            START_CAP, END_CAP,  // 0: Butt, 1: Square, 2: Round (3-5 are not supported by ThorVG)
            JOIN,  // 0: Miter-join, 1: Auto-miter-bevel-join, 2: Auto-miter-round-join, 3: Bevel-join, 4: Round-join
            DASH_OFFSET, AUTO_JOIN_LIMIT  // TODO: dash pattern is not exposed yet, so DASH_OFFSET has no effect
        };
        void setStrokeOption(StrokeOption opt, double value);
        double getStrokeOption(StrokeOption opt) const;

        void translate(const osg::Vec2& pos, bool postMult);
        void scale(const osg::Vec2& scale, bool postMult);
        void rotate(float angle, bool postMult);
        void setTransform(const osg::Matrix3& transform);
        osg::Matrix3 getTransform() const;

        void clear(const osg::Vec4f& rect = osg::Vec4());
        void fillBackground(const osg::Vec4f& color);

        enum BlendMode
        {
            SourceOver = 0, SourceCopy = 1, // SrcIn, SrcOut, SrcAtop,
            DestinationOver = 5, DestinationCopy = 6,  // DstIn, DstOut, DstAtop
            XOR = 10, Clear = 11, Plus = 12, Minus = 13, Modulate = 14, Multiply = 15,
            Screen = 16, Overlay = 17, Darken = 18, Lighten = 19,
            // ColorDodge, ColorBurn, LinearDodge, LinearBurn, PinLight
            HardLight = 25, SoftLight = 26, Difference = 27, Exclusion = 28
        };
        void setBlendOperator(BlendMode value);

        void setDrawingInThread(int b);

    protected:
        bool testDrawingInThread(int b);
        void destroyDrawingThread();

        osg::ref_ptr<osg::Referenced> _tvgData;
        OpenThreads::Thread* _thread;
        OpenThreads::Mutex _mutex;
        int _drawingInThread;
        bool _drawing;
    };
}

#endif
