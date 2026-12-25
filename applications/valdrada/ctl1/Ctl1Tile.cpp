#include <osg/io_utils>
#include <osg/Version>
#include <osg/Math>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Texture2D>
#include <osg/GLExtensions>
#include <osg/State>
#include <osgUtil/SmoothingVisitor>
#include <osgDB/Options>
#include <readerwriter/Utilities.h>
#include "Ctl1Shader.h"
#include "Ctl1BuildingFilter.h"
#include "Ctl1GroundFilter.h"
#include "Ctl1Signals.h"
#include "Ctl1Lamps.h"
#include "Ctl1Tile.h"
#include <cfloat>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>
#include <algorithm>

namespace osgVerseCtl1
{
    // The client's byte/texture colors are sRGB, but the pipeline treats vertex
    // colors as linear albedo (std_gbuffer: diffuse = tex * color), so every
    // color read from the CTL1 data passes through the sRGB transfer function.
    static float srgbToLinear(float c)
    { return (c <= 0.04045f) ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
    static osg::Vec4 srgbToLinear(const osg::Vec4& c)
    { return osg::Vec4(srgbToLinear(c.r()), srgbToLinear(c.g()), srgbToLinear(c.b()), c.a()); }

    static unsigned int readU32LE(const unsigned char* p)
    {
        return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
    }

    // Minimal JSON value reader for the tile header (objects, arrays, strings,
    // numbers, true/false/null). Values map: object -> map<string,Value> etc.
    struct JsonValue
    {
        enum Type { NIL, BOOL, NUMBER, STRING, ARRAY, OBJECT } type = NIL;
        bool b = false; double num = 0.0; std::string str;
        std::vector<JsonValue> arr; std::map<std::string, JsonValue> obj;
        const JsonValue* find(const char* key) const
        {
            std::map<std::string, JsonValue>::const_iterator itr = obj.find(key);
            return itr == obj.end() ? NULL : &(itr->second);
        }
        double number(double defVal = 0.0) const { return type == NUMBER ? num : defVal; }
        int integer(int defVal = 0) const { return type == NUMBER ? (int)num : defVal; }
    };

    struct JsonParser
    {
        const char* p; const char* end;
        void skipWs() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p; }
        bool parseValue(JsonValue& v)
        {
            skipWs(); if (p >= end) return false;
            switch (*p)
            {
            case '{': return parseObject(v);
            case '[': return parseArray(v);
            case '"': v.type = JsonValue::STRING; return parseString(v.str);
            case 't': if (end - p < 4) return false; v.type = JsonValue::BOOL; v.b = true; p += 4; return true;
            case 'f': if (end - p < 5) return false; v.type = JsonValue::BOOL; v.b = false; p += 5; return true;
            case 'n': if (end - p < 4) return false; v.type = JsonValue::NIL; p += 4; return true;
            default: return parseNumber(v);
            }
        }
        bool parseObject(JsonValue& v)
        {
            v.type = JsonValue::OBJECT; ++p;
            skipWs(); if (p < end && *p == '}') { ++p; return true; }
            while (p < end)
            {
                skipWs(); if (*p != '"') return false;
                std::string key; if (!parseString(key)) return false;
                skipWs(); if (*p != ':') return false; ++p;
                JsonValue item; if (!parseValue(item)) return false;
                v.obj[key] = item;
                skipWs(); if (*p == ',') { ++p; continue; }
                if (*p == '}') { ++p; return true; }
                return false;
            }
            return false;
        }
        bool parseArray(JsonValue& v)
        {
            v.type = JsonValue::ARRAY; ++p;
            skipWs(); if (p < end && *p == ']') { ++p; return true; }
            while (p < end)
            {
                JsonValue item; if (!parseValue(item)) return false;
                v.arr.push_back(item);
                skipWs(); if (*p == ',') { ++p; continue; }
                if (*p == ']') { ++p; return true; }
                return false;
            }
            return false;
        }
        bool parseString(std::string& s)
        {
            ++p; s.clear();
            while (p < end && *p != '"')
            {
                if (*p == '\\' && p + 1 < end)
                {
                    ++p;
                    switch (*p)
                    {
                    case '"': s += '"'; break;  case '\\': s += '\\'; break;
                    case '/': s += '/'; break;  case 'n': s += '\n'; break;
                    case 't': s += '\t'; break; case 'r': s += '\r'; break;
                    case 'b': s += '\b'; break; case 'f': s += '\f'; break;
                    case 'u':  // keep ASCII only, others as '?'
                        {
                            if (p + 4 < end) { unsigned int cp = hex4(p + 1); s += (cp < 128) ? (char)cp : '?'; p += 4; }
                        }
                        break;
                    default: s += *p; break;
                    }
                    ++p;
                }
                else s += *p++;
            }
            if (p >= end) return false;
            ++p; return true;
        }
        bool parseNumber(JsonValue& v)
        {
            v.type = JsonValue::NUMBER; v.num = 0.0;
            const char* q = p; bool neg = false;
            if (*q == '-') { neg = true; ++q; }
            double integer = 0.0, frac = 0.0, fracScale = 0.1;
            while (q < end && *q >= '0' && *q <= '9') { integer = integer * 10.0 + (*q - '0'); ++q; }
            if (q < end && *q == '.')
            {
                ++q;
                while (q < end && *q >= '0' && *q <= '9') { frac += (*q - '0') * fracScale; fracScale *= 0.1; ++q; }
            }
            v.num = (neg ? -1.0 : 1.0) * (integer + frac);
            p = q; return true;
        }
        unsigned int hex4(const char* q)
        {
            unsigned int v = 0;
            for (int i = 0; i < 4; ++i)
            {
                char c = q[i];
                v <<= 4;
                if (c >= '0' && c <= '9') v |= (c - '0');
                else if (c >= 'a' && c <= 'f') v |= (c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') v |= (c - 'A' + 10);
            }
            return v;
        }
    };

    bool load(std::istream& in, Tile& tile)
    {
        // Slurp the whole stream (works for files and network streams alike)
        in.seekg(0, std::ios::end);
        std::streamoff size = -1;
        if (in.good()) size = (std::streamoff)in.tellg();
        in.seekg(0, std::ios::beg);
        if (size > 0)
        {
            tile.buffer.resize((size_t)size);
            in.read((char*)&tile.buffer[0], (std::streamsize)size);
        }
        else
        {
            tile.buffer.clear();
            char chunk[65536];
            while (in.read(chunk, sizeof(chunk)) || in.gcount() > 0)
                tile.buffer.insert(tile.buffer.end(), chunk, chunk + in.gcount());
        }
        if (tile.buffer.size() < 12) return false;

        const unsigned char* p = &tile.buffer[0];
        if (readU32LE(p) != 0x43544C31) return false;  // 'CTL1' little-endian
        unsigned int hLen = readU32LE(p + 4);
        if (hLen == 0 || 8u + hLen > tile.buffer.size()) return false;

        std::string headerJson((const char*)(p + 8), (size_t)hLen);
        JsonParser jp; jp.p = headerJson.c_str(); jp.end = jp.p + headerJson.size();
        JsonValue root; if (!jp.parseValue(root) || root.type != JsonValue::OBJECT) return false;

        tile.v = root.find("v") ? root.find("v")->integer() : 0;
        // Macro (far LoD) headers carry mx/mz/scale instead of tx/tz/res
        tile.isMacro = (root.find("scale") != NULL || root.find("mx") != NULL);
        if (tile.isMacro)
        {
            tile.mx = root.find("mx") ? root.find("mx")->integer() : 0;
            tile.mz = root.find("mz") ? root.find("mz")->integer() : 0;
            tile.scale = root.find("scale") ? root.find("scale")->number(0.125) : 0.125;
        }
        tile.tx = root.find("tx") ? root.find("tx")->integer() : 0;
        tile.tz = root.find("tz") ? root.find("tz")->integer() : 0;
        tile.res = root.find("res") ? root.find("res")->integer(32) : 32;
        const JsonValue* origin = root.find("origin");
        if (origin && origin->type == JsonValue::ARRAY && origin->arr.size() >= 2)
        { tile.origin[0] = origin->arr[0].number(); tile.origin[1] = origin->arr[1].number(); }
        const JsonValue* names = root.find("names");
        if (names && names->type == JsonValue::ARRAY)
            for (size_t i = 0; i < names->arr.size(); ++i) tile.names.push_back(names->arr[i].str);
        const JsonValue* nodesV = root.find("nodes");
        if (nodesV && nodesV->type == JsonValue::ARRAY)
            for (size_t i = 0; i < nodesV->arr.size(); ++i)
            {
                std::vector<double> nd;
                for (size_t j = 0; j < nodesV->arr[i].arr.size(); ++j) nd.push_back(nodesV->arr[i].arr[j].number());
                tile.nodes.push_back(nd);
            }

        tile.headerBase = 8 + hLen + ((4 - ((8 + hLen) % 4)) % 4);
        const JsonValue* sectionsV = root.find("sections");
        if (!sectionsV || sectionsV->type != JsonValue::ARRAY) return false;
        for (size_t i = 0; i < sectionsV->arr.size(); ++i)
        {
            const JsonValue& s = sectionsV->arr[i];
            const JsonValue* n = s.find("name"); const JsonValue* t = s.find("type");
            if (!n || !t) continue;
            Section sec; sec.name = n->str; sec.type = t->str;
            sec.offset = s.find("offset") ? (unsigned int)s.find("offset")->number() : 0;
            sec.bytes = s.find("bytes") ? (unsigned int)s.find("bytes")->number() : 0;
            sec.length = s.find("length") ? (unsigned int)s.find("length")->number() : 0;
            if (tile.headerBase + sec.offset + sec.bytes > tile.buffer.size()) return false;
            tile.sections[sec.name] = sec;
        }
        return true;
    }

    // ---- geometry helpers -----------------------------------------------------

    static osg::Geometry* newGeometry(bool vboOnly = true)
    {
        osg::Geometry* geom = new osg::Geometry;
        geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(vboOnly);
        return geom;
    }

    // GLCore stores glVertexAttribDivisor() in the currently bound VAO, while an
    // OSG StateAttribute is applied before Drawable::draw() binds that VAO. Set
    // the divisors in a draw callback instead (same pattern as LoadSceneGLTF).
    class FurnInstanceDivisorCallback : public osg::Drawable::DrawCallback
    {
    public:
        FurnInstanceDivisorCallback() {}
        FurnInstanceDivisorCallback(const FurnInstanceDivisorCallback& rhs,
                                    const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
            : osg::Drawable::DrawCallback(rhs, op), _slots(rhs._slots) {}
        META_Object(osgVerseCtl1, FurnInstanceDivisorCallback)

        void addSlot(unsigned int slot) { _slots.push_back(slot); }
        virtual void drawImplementation(osg::RenderInfo& renderInfo,
                                        const osg::Drawable* drawable) const
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
            osg::State* state = renderInfo.getState();
            const osg::GLExtensions* ext = state ? state->get<osg::GLExtensions>() : NULL;
            if (ext && ext->glVertexAttribDivisor)
                for (size_t i = 0; i < _slots.size(); ++i)
                    ext->glVertexAttribDivisor(_slots[i], 1);
            drawable->drawImplementation(renderInfo);
            if (ext && ext->glVertexAttribDivisor)
                for (size_t i = 0; i < _slots.size(); ++i)
                    ext->glVertexAttribDivisor(_slots[i], 0);
#else
            typedef void (GL_APIENTRY *PFNGLVERTEXATTRIBDIVISORPROC)(GLuint index, GLuint divisor);
            PFNGLVERTEXATTRIBDIVISORPROC divisorFunc = NULL;
            osg::setGLExtensionFuncPtr(divisorFunc, "glVertexAttribDivisor", "glVertexAttribDivisorARB");
            if (divisorFunc)
                for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 1);
            drawable->drawImplementation(renderInfo);
            if (divisorFunc)
                for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 0);
#endif
        }
    protected:
        std::vector<unsigned int> _slots;
    };

    // ---- procedural ground materials (the client's GND_GLSL / GT13 / GM28) -----
    // The client ground is a fully procedural fragment shader; we reproduce its
    // visual content in two layers that need NO shader changes, because the
    // standard gbuffer already computes diffuse = tex(uv0) * color:
    //  - a low-frequency "mill-and-pave lot" field modulating the vertex colours:
    //    80 m block faces laid on the Manhattan grid axes (MG_A/MG_B), log-uniform
    //    in [1/amp, amp] so the calibrated mean tone is held exactly (GT13);
    //  - tileable grain textures generated on the CPU and normalized per channel
    //    to a mean of 1.0 (GM28's mean-preserving detail), bound to the standard
    //    DiffuseMap/ShininessMap units with planar world-space UVs, which makes
    //    them seamless across tiles and lets the mip chain average the grain away
    //    so the far field keeps its calibrated tone.
    // POM / normal-map relief is deliberately not ported yet.

    static unsigned int procHash(unsigned int x)
    {
        x += 0x9E3779B9u; x ^= x >> 16;
        x *= 0x85EBCA6Bu; x ^= x >> 13;
        x *= 0xC2B2AE35u; x ^= x >> 16;
        return x;
    }
    static unsigned int procHash2(unsigned int a, unsigned int b, unsigned int seed)
    { return procHash(a ^ procHash(b + seed)); }
    static float procRand(unsigned int a, unsigned int b, unsigned int seed)
    { return (procHash2(a, b, seed) & 0xFFFFFFu) / 16777215.0f; }

    // Negative lattice coordinates wrap consistently through the unsigned cast
    static float procNoise(float x, float y, unsigned int seed)
    {
        float fx = floorf(x), fy = floorf(y);
        float u = (x - fx) * (x - fx) * (3.0f - 2.0f * (x - fx));
        float w = (y - fy) * (y - fy) * (3.0f - 2.0f * (y - fy));
        float n00 = procRand((unsigned int)(int)fx, (unsigned int)(int)fy, seed);
        float n10 = procRand((unsigned int)(int)fx + 1u, (unsigned int)(int)fy, seed);
        float n01 = procRand((unsigned int)(int)fx, (unsigned int)(int)fy + 1u, seed);
        float n11 = procRand((unsigned int)(int)fx + 1u, (unsigned int)(int)fy + 1u, seed);
        return (n00 * (1.0f - u) + n10 * u) * (1.0f - w) + (n01 * (1.0f - u) + n11 * u) * w;
    }
    static float procFbm(float x, float y, unsigned int seed, int oct)
    {
        float sum = 0.0f, amp = 1.0f, norm = 0.0f;
        for (int i = 0; i < oct; ++i)
        {
            sum += procNoise(x, y, seed + (unsigned int)i * 37u) * amp;
            norm += amp; x = x * 2.03f + 11.3f; y = y * 2.03f + 7.7f; amp *= 0.55f;
        }
        return sum / norm;
    }

    // The lot field: 80 m block faces on the street grid, mean-preserving
    static double lotScale(double wx, double wy, double pitch, unsigned int seed, double amp)
    {
        if (amp <= 1.0001) return 1.0;
        const double AX = 0.8744, AY = 0.4853;  // MG_A; MG_B is (-AY, AX)
        double gA = wx * AX + wy * AY;
        double gB = wx * (-AY) + wy * AX;
        long long cA = (long long)floor(gA / pitch), cB = (long long)floor(gB / pitch);
        double u = procRand((unsigned int)cA, (unsigned int)cB, seed);
        return exp((u * 2.0 - 1.0) * log(amp));
    }

    // Grain textures: kind 1 asphalt (2 m), 2 concrete + joint (4 m),
    // 3 lawn clumps (2.5 m), 4 urban soil (2 m); and their roughness maps
    // (ShininessMap: r occlusion, g roughness, b metallic)
    static osg::Image* makeGrainImage(int kind)
    {
        const int N = 512;
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(N, N, 1, GL_RGB, GL_UNSIGNED_BYTE);
        std::vector<double> mean(3, 0.0);
        unsigned char* data = img->data();
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                float px = (float)x, py = (float)y;
                float r = 1.0f, g = 1.0f, b = 1.0f;
                switch (kind)
                {
                case 1:  // asphalt: aggregate chips over a fbm weathering base
                    {
                        float mid = procFbm(px * 0.018f, py * 0.018f, 31u, 4);
                        float v = 0.86f + 0.28f * mid;
                        v *= 0.92f + 0.16f * procRand((unsigned int)x, (unsigned int)y, 57u);
                        unsigned int hc = procHash2((unsigned int)x, (unsigned int)y, 91u) % 1000u;
                        if (hc < 28u) v *= 1.30f + 0.35f * procRand((unsigned int)x, (unsigned int)y, 93u);
                        else if (hc > 962u) v *= 0.55f + 0.22f * procRand((unsigned int)x, (unsigned int)y, 95u);
                        r = g = b = v;
                    }
                    break;
                case 2:  // concrete: broom finish + one control joint every repeat
                    {
                        float mid = procFbm(px * 0.010f, py * 0.010f, 47u, 4);
                        float v = 0.90f + 0.20f * mid;
                        v *= 0.96f + 0.08f * procNoise(px * 0.22f, py * 2.6f, 61u);
                        v *= 0.94f + 0.12f * procRand((unsigned int)x, (unsigned int)y, 67u);
                        if (y < 3) v *= 0.50f;        // the joint's dark floor (7.8 mm/texel -> ~2.3 cm)
                        else if (y < 6) v *= 1.18f;   // its proud lip
                        r = g = b = v;
                    }
                    break;
                case 3:  // lawn: blade streaks and coarse clumps, dry-tinted patches
                    {
                        float clump = procFbm(px * 0.020f, py * 0.020f, 71u, 4);
                        float blade = procNoise(px * 2.4f, py * 0.35f, 73u);
                        float v = 0.78f + 0.44f * clump;
                        v *= 0.86f + 0.28f * blade;
                        float dry = procFbm(px * 0.006f, py * 0.006f, 79u, 3);
                        dry = osg::clampBetween((dry - 0.55f) / 0.35f, 0.0f, 1.0f);
                        r = v * (1.0f + 0.18f * dry);
                        g = v * (1.0f - 0.02f * dry);
                        b = v * (1.0f - 0.25f * dry);
                    }
                    break;
                default:  // 4: urban soil, fbm clods with sparse rubble specks
                    {
                        float mid = procFbm(px * 0.016f, py * 0.016f, 83u, 4);
                        float v = 0.82f + 0.36f * mid;
                        v *= 0.92f + 0.16f * procRand((unsigned int)x, (unsigned int)y, 87u);
                        unsigned int hc = procHash2((unsigned int)x, (unsigned int)y, 89u) % 1000u;
                        if (hc < 10u) v *= 1.45f;
                        r = v * 1.04f; g = v; b = v * 0.88f;
                    }
                    break;
                }
                size_t k = ((size_t)y * N + x) * 3;
                mean[0] += r; mean[1] += g; mean[2] += b;
                data[k] = (unsigned char)osg::clampBetween(r * 127.5f, 0.0f, 255.0f);
                data[k + 1] = (unsigned char)osg::clampBetween(g * 127.5f, 0.0f, 255.0f);
                data[k + 2] = (unsigned char)osg::clampBetween(b * 127.5f, 0.0f, 255.0f);
            }
        // Per-channel normalization to an exact mean of 1.0 keeps the calibrated
        // style colour untouched by the detail layer at every mip level
        double inv[3] = { 255.0 / (mean[0] / (N * N)), 255.0 / (mean[1] / (N * N)), 255.0 / (mean[2] / (N * N)) };
        for (size_t i = 0; i < (size_t)N * N * 3; i += 3)
            for (int c = 0; c < 3; ++c)
                data[i + c] = (unsigned char)osg::clampBetween(data[i + c] * inv[c], 0.0, 255.0);
        return img.release();
    }

    static osg::Image* makeRoughnessImage(int kind)
    {
        // Asphalt is rougher in the wheel-worn mid field, concrete smoother on
        // its broom ridges; both keep a mean so the authored look does not drift.
        // Alpha carries a tileable height field for the shader's parallax
        // occlusion mapping: the GBuffer samples only .rgb, so no extra unit.
        const int N = 256;
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(N, N, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        double sum = 0.0;
        unsigned char* data = img->data();
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                float px = (float)x, py = (float)y;
                float mid = procFbm(px * 0.02f, py * 0.02f, 101u, 3);
                float rough;
                if (kind == 1) rough = 0.52f + 0.22f * (mid - 0.5f) + 0.10f * (procRand((unsigned int)x, (unsigned int)y, 103u) - 0.5f);
                else rough = 0.62f + 0.16f * (mid - 0.5f) + 0.08f * (procRand((unsigned int)x, (unsigned int)y, 103u) - 0.5f);
                rough = osg::clampBetween(rough, 0.25f, 1.0f);
                sum += rough;

                // Height field (tileable via the same noise as the grain):
                // asphalt chips, concrete broom ridges + control joints, grass
                // clumps, soil clods. The shader's POM marches through .a.
                float h;
                if (kind == 1)
                    h = 0.42f + 0.34f * procFbm(px * 0.10f, py * 0.10f, 151u, 3)
                              + 0.24f * procNoise(px * 0.55f, py * 0.55f, 153u);
                else if (kind == 2)
                {
                    h = 0.46f + 0.28f * procFbm(px * 0.05f, py * 0.05f, 155u, 3)
                              + 0.18f * procNoise(px * 0.80f, py * 0.20f, 157u);
                    if (y < 3 || y > N - 4) h *= 0.55f;
                }
                else if (kind == 3)
                    h = 0.38f + 0.44f * procFbm(px * 0.04f, py * 0.04f, 159u, 4)
                              + 0.18f * procNoise(px * 1.2f, py * 0.4f, 161u);
                else
                    h = 0.44f + 0.38f * procFbm(px * 0.06f, py * 0.06f, 163u, 4)
                              + 0.18f * procRand((unsigned int)x, (unsigned int)y, 165u);

                size_t k = ((size_t)y * N + x) * 4;
                data[k] = (unsigned char)(235u);            // occlusion ~0.92
                data[k + 1] = (unsigned char)(rough * 255.0f);
                data[k + 2] = 0;                            // metallic 0
                data[k + 3] = (unsigned char)osg::clampBetween(h, 0.0f, 1.0f) * 255u;
            }
        double invG = 255.0 / (sum / (N * N));
        double g0 = (kind == 1 ? 0.52f : 0.62f);
        double scale = invG * g0 / 255.0;  // re-center the mean on the authored value
        for (size_t i = 0; i < (size_t)N * N * 4; i += 4)
            data[i + 1] = (unsigned char)osg::clampBetween(data[i + 1] * scale, 0.0, 255.0);
        return img.release();
    }

    static osg::Texture2D* getGroundTexture(int kind, bool roughness)
    {
        static osg::ref_ptr<osg::Texture2D> s_albedo[5], s_rough[5];
        if (kind <= 0 || kind > 4) return NULL;
        osg::ref_ptr<osg::Texture2D>& slot = roughness ? s_rough[kind] : s_albedo[kind];
        if (!slot.valid())
        {
            slot = new osg::Texture2D(roughness ? makeRoughnessImage(kind) : makeGrainImage(kind));
            slot->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
            slot->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
            slot->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
            slot->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
            slot->setMaxAnisotropy(8);
            slot->setUnRefImageDataAfterApply(true);
        }
        return slot.get();
    }

    // Baked ground AO: a small 2D segment/point field in world XY. Ground
    // vertices sample it once at build time and store the result in colour
    // alpha; Ctl1Shader's DETAIL_AO variant turns that into a diffuse multiply.
    // The clamp stays above std_gbuffer's 0.1 alpha discard threshold.
    struct GroundAOSegment
    {
        float ax, ay, bx, by, invLen2, radius, strength;
    };
    class GroundAOField
    {
    public:
        typedef std::pair<int, int> CellKey;

        static float cellSize() { return 8.0f; }

        void addSegment(float ax, float ay, float bx, float by, float radius, float strength)
        {
            if (radius <= 0.0f || strength <= 0.0f) return;
            GroundAOSegment s;
            s.ax = ax; s.ay = ay; s.bx = bx; s.by = by;
            s.radius = radius; s.strength = strength;
            float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
            s.invLen2 = (l2 > 1e-6f) ? 1.0f / l2 : 0.0f;
            _segments.push_back(s);

            float c = cellSize();
            int i0 = (int)floorf((osg::minimum(ax, bx) - radius) / c);
            int i1 = (int)floorf((osg::maximum(ax, bx) + radius) / c);
            int j0 = (int)floorf((osg::minimum(ay, by) - radius) / c);
            int j1 = (int)floorf((osg::maximum(ay, by) + radius) / c);
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i)
                    _cells[CellKey(i, j)].push_back(_segments.size() - 1);
        }

        void addPoint(float x, float y, float radius, float strength)
        { addSegment(x, y, x, y, radius, strength); }

        bool empty() const { return _segments.empty(); }

        float sample(float x, float y) const
        {
            if (_segments.empty()) return 1.0f;
            float c = cellSize();
            std::map<CellKey, std::vector<size_t> >::const_iterator itr =
                _cells.find(CellKey((int)floorf(x / c), (int)floorf(y / c)));
            if (itr == _cells.end()) return 1.0f;

            float occlusion = 0.0f;
            const std::vector<size_t>& ids = itr->second;
            for (size_t k = 0; k < ids.size(); ++k)
            {
                const GroundAOSegment& s = _segments[ids[k]];
                float t = 0.0f;
                if (s.invLen2 > 0.0f)
                {
                    t = ((x - s.ax) * (s.bx - s.ax) + (y - s.ay) * (s.by - s.ay)) * s.invLen2;
                    t = osg::clampBetween(t, 0.0f, 1.0f);
                }
                float dx = x - (s.ax + (s.bx - s.ax) * t);
                float dy = y - (s.ay + (s.by - s.ay) * t);
                float d = sqrtf(dx * dx + dy * dy);
                if (d >= s.radius) continue;
                float f = 1.0f - d / s.radius;
                occlusion += s.strength * f * f * (3.0f - 2.0f * f);
            }
            return osg::clampBetween(1.0f - occlusion, 0.48f, 1.0f);
        }

    protected:
        std::vector<GroundAOSegment> _segments;
        std::map<CellKey, std::vector<size_t> > _cells;
    };

    // P1.7 puddle mask from the carved terrain heightfield. A local depression
    // relative to a 2 m neighbourhood becomes a puddle; a world-space fbm breaks
    // up the edge. The mask is delivered to the shader in texCoord1.y, so it
    // costs a vertex attribute but no sampler or texture unit.
    class PuddleField
    {
    public:
        PuddleField() : _res(0), _cell(1.0), _ox(0.0), _oz(0.0) {}
        explicit PuddleField(const Tile& tile) { init(tile); }

        bool empty() const { return _grid.empty(); }

        void init(const Tile& tile)
        {
            size_t count = 0; const float* grid = tile.data<float>("terrain", count);
            int n = tile.res + 1;
            _res = tile.res;
            _ox = tile.origin[0]; _oz = tile.origin[1];
            if (_res < 1) { _grid.clear(); return; }
            _cell = 512.0 / (double)_res;
            if (!grid || (int)count != n * n) { _grid.clear(); return; }
            _grid.assign(grid, grid + count);
        }

        float sample(float wx, float wy) const
        {
            if (_grid.empty()) return 0.0f;
            float h = sampleHeight(wx, wy);
            float ring = 0.25f * (sampleHeight(wx + 4.0f, wy) + sampleHeight(wx - 4.0f, wy) +
                                  sampleHeight(wx, wy + 4.0f) + sampleHeight(wx, wy - 4.0f));
            float depth = ring - h;
            float d = osg::clampBetween((depth - 0.005f) / 0.07f, 0.0f, 1.0f);
            float dip = d * d * (3.0f - 2.0f * d);
            // Low absolute elevation keeps puddles along the waterfront and in
            // sunken parks; the noise threshold breaks them into irregular
            // patches instead of one continuous shiny sheet.
            float e = osg::clampBetween((h - 0.5f) / 8.0f, 0.0f, 1.0f);
            float low = 1.0f - e * e * (3.0f - 2.0f * e);
            float n = procFbm(wx * 0.09f, wy * 0.09f, 211u, 3) * 0.6f +
                      procFbm(wx * 0.42f, wy * 0.42f, 227u, 2) * 0.4f;
            float q = osg::clampBetween((n - 0.48f) / 0.20f, 0.0f, 1.0f);
            float patch = q * q * (3.0f - 2.0f * q);
            return osg::clampBetween(low * patch * 0.85f + dip * 0.30f, 0.0f, 1.0f);
        }

    protected:
        float sampleHeight(float wx, float wy) const
        {
            int n = _res + 1;
            float lx = (float)((wx - _ox) / _cell), lz = (float)((-wy - _oz) / _cell);
            lx = osg::clampBetween(lx, 0.0f, (float)_res);
            lz = osg::clampBetween(lz, 0.0f, (float)_res);
            int i = osg::minimum((int)floorf(lx), _res - 1);
            int j = osg::minimum((int)floorf(lz), _res - 1);
            float u = lx - (float)i, v = lz - (float)j;
            float h00 = _grid[(size_t)(j * n + i)], h10 = _grid[(size_t)(j * n + i + 1)];
            float h01 = _grid[(size_t)((j + 1) * n + i)], h11 = _grid[(size_t)((j + 1) * n + i + 1)];
            return (h00 * (1.0f - u) + h10 * u) * (1.0f - v) +
                   (h01 * (1.0f - u) + h11 * u) * v;
        }

        int _res;
        double _cell, _ox, _oz;
        std::vector<float> _grid;
    };

    // Occluders mirror what the tile actually draws: building footprints,
    // tree trunks/crowns and the deduplicated curb edges. A tile is only 512m
    // wide, so this stays cheap even for the unindexed ground triangle soups.
    static void buildGroundAOField(const Tile& tile, GroundAOField& field)
    {
        const double ox = tile.origin[0], oz = tile.origin[1];
        size_t xzCount = 0; const float* xz = tile.data<float>("bldgXZ", xzCount);
        size_t metaCount = 0; const unsigned char* meta = tile.data<unsigned char>("bldg", metaCount);
        if (xz && meta && metaCount >= 44)
        {
            const size_t bldgCount = metaCount / 44;
            for (size_t b = 0; b < bldgCount; ++b)
            {
                const unsigned char* rec = meta + b * 44;
                unsigned int start = readU32LE(rec);
                unsigned int len = (unsigned int)rec[4] | ((unsigned int)rec[5] << 8);
                float height = *(const float*)(rec + 12);
                if (len < 3 || height <= 0.0f || start * 2 + (size_t)len * 2 > xzCount) continue;
                float radius = osg::clampBetween(2.0f + height * 0.075f, 3.0f, 9.5f);
                float strength = osg::clampBetween(0.20f + height * 0.005f, 0.22f, 0.40f);
                for (unsigned int k = 0; k < len; ++k)
                {
                    unsigned int k2 = (k + 1) % len;
                    float ax = (float)(ox + xz[(size_t)(start + k) * 2]);
                    float ay = (float)(-(oz + xz[(size_t)(start + k) * 2 + 1]));
                    float bx = (float)(ox + xz[(size_t)(start + k2) * 2]);
                    float by = (float)(-(oz + xz[(size_t)(start + k2) * 2 + 1]));
                    field.addSegment(ax, ay, bx, by, radius, strength);
                }
            }
        }

        size_t furnCount = 0; const unsigned char* furn = tile.data<unsigned char>("furn", furnCount);
        if (furn && furnCount >= 20)
            for (size_t i = 0; i + 20 <= furnCount; i += 20)
            {
                const unsigned char* p = furn + i;
                if (p[0] != 1) continue;  // TREE
                float x = (float)(ox + *(const float*)(p + 4));
                float y = (float)(-(oz + *(const float*)(p + 12)));
                field.addPoint(x, y, 1.1f, 0.32f);
                field.addPoint(x, y, 4.2f, 0.11f);
            }

        size_t curbCount = 0; const float* curb = tile.data<float>("curb", curbCount);
        if (curb && curbCount >= 9)
        {
            typedef std::pair<long long, long long> QPoint;
            typedef std::pair<QPoint, QPoint> EdgeKey;
            std::set<EdgeKey> seen;
            auto quant = [](float v) -> long long
            { return (long long)floorf(v * 20.0f + 0.5f); };
            for (size_t i = 0; i + 8 < curbCount; i += 9)
            {
                osg::Vec2 wp[3];
                for (int q = 0; q < 3; ++q)
                    wp[q].set((float)(ox + curb[i + q * 3]),
                              (float)(-(oz + curb[i + q * 3 + 2])));
                for (int q = 0; q < 3; ++q)
                {
                    const osg::Vec2& a = wp[q]; const osg::Vec2& b = wp[(q + 1) % 3];
                    if (fabsf(a.x() - b.x()) + fabsf(a.y() - b.y()) < 0.05f) continue;
                    QPoint qa(quant(a.x()), quant(a.y())), qb(quant(b.x()), quant(b.y()));
                    if (qb < qa) std::swap(qa, qb);
                    if (!seen.insert(EdgeKey(qa, qb)).second) continue;
                    field.addSegment(a.x(), a.y(), b.x(), b.y(), 1.6f, 0.11f);
                }
            }
        }
    }

    // Carved terrain heightfield: (res+1)^2 grid over the 512m tile
    // TL26 lowering helper (defined after GROUND_STYLES below)
    static void lowerTerrainUnderSections(const Tile& tile, const float* grid,
                                          std::vector<float>& terrDraw, int res);

    static osg::Geometry* makeTerrain(const Tile& tile, const GroundAOField* ao = NULL,
                                      const PuddleField* puddles = NULL)
    {
        size_t count = 0; const float* grid = tile.data<float>("terrain", count);
        if (!grid) return NULL;
        int res = tile.res, n = res + 1;
        if ((int)count != n * n) return NULL;
        const double cell = 512.0 / (double)res;
        const double ox = tile.origin[0], oz = tile.origin[1];

        // TL26 (client/src/world/assemble.js:2908): the drawn grid sits 0.12m
        // below its samples (and below the ground sections laid on it), otherwise
        // it z-fights with asphalt/grass/water at the same grade.
        std::vector<float> terrDraw(n * n);
        for (int k = 0; k < n * n; ++k) terrDraw[k] = grid[k] - 0.12f;
        lowerTerrainUnderSections(tile, grid, terrDraw, res);
        // levels a layer asked for (the terrace's pit, the drive's lift)
        {
            std::vector<float> graded;
            if (osgVerse::Ctl1GroundFilter::applyTerrain(&terrDraw[0], terrDraw.size(), res,
                                                         ox, oz, graded))
                terrDraw.swap(graded);
        }

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(n * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                (*va)[j * n + i] = osg::Vec3((float)(ox + i * cell), (float)(-(oz + j * cell)), terrDraw[j * n + i]);

        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        for (int j = 0; j < res; ++j)
            for (int i = 0; i < res; ++i)
            {
                unsigned int vi = i + j * n;
                // CCW seen from +Z (the grid runs X+, then -Y per row)
                de->push_back(vi); de->push_back(vi + n); de->push_back(vi + 1);
                de->push_back(vi + n); de->push_back(vi + n + 1); de->push_back(vi + 1);
            }
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        geom->setVertexArray(va.get()); geom->addPrimitiveSet(de.get());
        osg::Vec4 base = srgbToLinear(osg::Vec4(0.431f, 0.447f, 0.376f, 1.0f));  // #6E7260 urban soil
        osg::ref_ptr<osg::Vec2Array> ua = new osg::Vec2Array(n * n);
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(n * n);
        osg::ref_ptr<osg::Vec4Array> pua = puddles ? new osg::Vec4Array(n * n) : NULL;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
            {
                double wx = ox + i * cell, wy = -(oz + j * cell);
                size_t k = (size_t)j * n + i;
                (*ua)[k] = osg::Vec2((float)(wx / 2.0), (float)(wy / 2.0));
                double lt = lotScale(wx, wy, 80.0, 17u, 1.12);   // mild lot on the soil
                (*ca)[k] = osg::Vec4((float)(base.r() * lt), (float)(base.g() * lt),
                                     (float)(base.b() * lt),
                                     ao ? ao->sample((float)wx, (float)wy) : 1.0f);
                if (pua.get()) (*pua)[k] = osg::Vec4(0.0f, puddles->sample((float)wx, (float)wy), 0.0f, 1.0f);
            }
        geom->setTexCoordArray(0, ua.get(), osg::Array::BIND_PER_VERTEX);
        if (pua.get()) geom->setTexCoordArray(1, pua.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        // osg_Tangent (attribute 6) keeps the GBuffer's normal-mapping path alive
        // for the height-derived asphalt bump; a flat +X basis is enough here.
        osg::ref_ptr<osg::Vec4Array> ta = new osg::Vec4Array(n * n);
        for (size_t k = 0; k < ta->size(); ++k)
            (*ta)[k] = osg::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        geom->setVertexAttribArray(6, ta.get(), osg::Array::BIND_PER_VERTEX);
        osg::StateSet* ss = geom->getOrCreateStateSet();
        ss->setTextureAttributeAndModes(0, getGroundTexture(4, false), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(3, getGroundTexture(4, true), osg::StateAttribute::ON);
        osgUtil::SmoothingVisitor::smooth(*geom);
        return geom.release();
    }

    // Ground material sections: unindexed triangle soups of (x, y, z) floats,
    // x/z tile-local, y absolute elevation. One geometry per section.
    //
    // Colors are sRGB references (converted to linear at use): textured ones use
    // the mean of the client's own <name>_col.jpg texture; painted/rail families
    // are eyeballed against Street View. Stored as linear-1 sRGB floats.
    // texKind -> procedural grain texture (0 none, 1 asphalt, 2 concrete,
    // 3 lawn, 4 soil); repeat = metres per texture tile; lotAmp = the GT13
    // block-face lot amplitude (1.0 = off). Paints and rail sections stay flat.
    struct GroundStyle
    {
        const char* name; osg::Vec4 color;
        int texKind; float repeat; double lotAmp;
    };
    static const GroundStyle GROUND_STYLES[] =
    {
        { "asphalt",  osg::Vec4(0.169f, 0.169f, 0.157f, 1.0f), 1, 2.0f, 1.38 },  // #2B2B28 asphalt_col mean
        { "sidewalk", osg::Vec4(0.294f, 0.250f, 0.211f, 1.0f), 2, 4.0f, 1.12 },  // #4B4036 paving_col mean
        { "curb",     osg::Vec4(0.470f, 0.450f, 0.409f, 1.0f), 0, 4.0f, 1.0 },   // #787368 concrete_col mean
        { "paintW",   osg::Vec4(0.847f, 0.839f, 0.816f, 1.0f), 0, 1.0f, 1.0 },   // #D8D6D0 aged thermoplastic
        { "paintY",   osg::Vec4(0.824f, 0.643f, 0.133f, 1.0f), 0, 1.0f, 1.0 },   // #D2A422
        { "paintG",   osg::Vec4(0.243f, 0.557f, 0.306f, 1.0f), 0, 1.0f, 1.0 },   // #3E8E4E
        { "grass",    osg::Vec4(0.353f, 0.478f, 0.227f, 1.0f), 3, 2.5f, 1.12 },  // #5A7A3A lawn
        { "grassU",   osg::Vec4(0.384f, 0.502f, 0.290f, 1.0f), 3, 2.5f, 1.12 },  // #62804A campus lawn
        { "path",     osg::Vec4(0.541f, 0.478f, 0.361f, 1.0f), 4, 2.0f, 1.0 },   // #8A7A5C soil trail
        { "brick",    osg::Vec4(0.710f, 0.573f, 0.455f, 1.0f), 2, 2.0f, 1.0 },   // #B59274 brick_col mean
        { "gutter",   osg::Vec4(0.137f, 0.137f, 0.122f, 1.0f), 0, 1.0f, 1.0 },   // #23231F tar seam
        { "busred",   osg::Vec4(0.659f, 0.196f, 0.149f, 1.0f), 0, 1.0f, 1.0 },   // #A83226 bus lane
        { "warn",     osg::Vec4(0.784f, 0.604f, 0.157f, 1.0f), 0, 1.0f, 1.0 },   // #C89A28
        { "warnIron", osg::Vec4(0.431f, 0.439f, 0.463f, 1.0f), 0, 1.0f, 1.0 },   // #6E7076
        { "plaza",    osg::Vec4(0.337f, 0.340f, 0.330f, 1.0f), 2, 4.0f, 1.10 },  // #565754 cpave_col mean
        { "gravel",   osg::Vec4(0.643f, 0.578f, 0.439f, 1.0f), 2, 2.0f, 1.0 },   // #A49370 cgranite_col mean
        { "apron",    osg::Vec4(0.431f, 0.459f, 0.439f, 1.0f), 0, 1.0f, 1.0 },   // #6E7570 shore apron
        { "rsteel",   osg::Vec4(0.557f, 0.565f, 0.580f, 1.0f), 0, 1.0f, 1.0 },   // #8E9094 rail steel
        { "rbal",     osg::Vec4(0.502f, 0.494f, 0.463f, 1.0f), 0, 1.0f, 1.0 },   // #807E76 ballast
        { "rtop",     osg::Vec4(0.420f, 0.408f, 0.369f, 1.0f), 0, 1.0f, 1.0 },   // #6B685E sleeper bed
        { "rtopA",    osg::Vec4(0.651f, 0.620f, 0.557f, 1.0f), 0, 1.0f, 1.0 },   // #A69E8E bearing section
        { "rwall",    osg::Vec4(0.549f, 0.541f, 0.510f, 1.0f), 0, 1.0f, 1.0 },   // #8C8A82 cut wall
    };

    // TL26 (assemble.js:2908-2948): each drawn grid vertex also stays 0.12 m
    // under the lowest section triangle touching its four cells, at most 1.5 m
    // below its own sample. Rail cuts and shore aprons are excluded exactly as
    // the client does: their beds lie far below grade and must not pull the
    // whole grid down (the section triangles themselves are still drawn).
    static void lowerTerrainUnderSections(const Tile& tile, const float* grid,
                                          std::vector<float>& terrDraw, int res)
    {
        const int n = res + 1;
        const double cw = 512.0 / (double)res;
        for (size_t s = 0; s < sizeof(GROUND_STYLES) / sizeof(GroundStyle); ++s)
        {
            const char* name = GROUND_STYLES[s].name;
            if (!strcmp(name, "apron") || !strcmp(name, "rsteel") || !strcmp(name, "rbal") ||
                !strcmp(name, "rtop") || !strcmp(name, "rtopA") || !strcmp(name, "rwall"))
                continue;
            size_t count = 0; const float* v = tile.data<float>(name, count);
            if (!v) continue;
            for (size_t i = 0; i + 8 < count; i += 9)
            {
                float x0 = osg::minimum(v[i], osg::minimum(v[i + 3], v[i + 6]));
                float x1 = osg::maximum(v[i], osg::maximum(v[i + 3], v[i + 6]));
                float z0 = osg::minimum(v[i + 2], osg::minimum(v[i + 5], v[i + 8]));
                float z1 = osg::maximum(v[i + 2], osg::maximum(v[i + 5], v[i + 8]));
                float y = osg::minimum(v[i + 1], osg::minimum(v[i + 4], v[i + 7])) - 0.12f;
                int i0 = osg::maximum(0, (int)floor(x0 / cw)), i1 = osg::minimum(res, (int)ceil(x1 / cw));
                int j0 = osg::maximum(0, (int)floor(z0 / cw)), j1 = osg::minimum(res, (int)ceil(z1 / cw));
                for (int j = j0; j <= j1; ++j)
                    for (int ii = i0; ii <= i1; ++ii)
                    {
                        size_t k = (size_t)j * n + ii;
                        if (k >= terrDraw.size()) continue;
                        if (y < terrDraw[k]) terrDraw[k] = osg::maximum(y, grid[k] - 1.62f);
                    }
            }
        }
    }

    static osg::Geometry* makeTriSoup(const float* v, size_t count, const osg::Vec4& color,
                                      double ox, double oz, int texKind = 0,
                                      float repeat = 2.0f, double lotAmp = 1.0,
                                      const GroundAOField* ao = NULL,
                                      const PuddleField* puddles = NULL)
    {
        size_t n = count / 3;
        if (n < 3) return NULL;
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(n);
        for (size_t i = 0; i < n; ++i)
            (*va)[i] = osg::Vec3((float)(ox + v[i * 3]), (float)(-(oz + v[i * 3 + 2])), v[i * 3 + 1]);

        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(n);
        // per-face normals of the triangle soup; guard against a dangling vertex
        // when the source data is not an exact multiple of 3 (heap corruption!)
        for (size_t i = 0; i + 2 < n; i += 3)
        {
            osg::Vec3 e1 = (*va)[i + 1] - (*va)[i], e2 = (*va)[i + 2] - (*va)[i];
            osg::Vec3 nrm = e1 ^ e2;
            if (nrm.z() < 0.0f) nrm = -nrm;  // ground pieces face up
            if (nrm.length() > 1e-8f) nrm.normalize(); else nrm.set(0.0f, 0.0f, 1.0f);
            (*na)[i] = nrm; (*na)[i + 1] = nrm; (*na)[i + 2] = nrm;
        }
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        geom->setVertexArray(va.get()); geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        osg::ref_ptr<osg::Vec4Array> ta = new osg::Vec4Array(n);
        for (size_t i = 0; i < ta->size(); ++i)
            (*ta)[i] = osg::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        geom->setVertexAttribArray(6, ta.get(), osg::Array::BIND_PER_VERTEX);

        // Planar world-space UVs: one texture address space for the whole city,
        // so the grain never repeats with the tile grid
        if (texKind > 0)
        {
            osg::ref_ptr<osg::Vec2Array> ua = new osg::Vec2Array(n);
            for (size_t i = 0; i < n; ++i)
                (*ua)[i] = osg::Vec2((float)((ox + v[i * 3]) / repeat), (float)(-(oz + v[i * 3 + 2]) / repeat));
            geom->setTexCoordArray(0, ua.get(), osg::Array::BIND_PER_VERTEX);
        }
        if (puddles)
        {
            osg::ref_ptr<osg::Vec4Array> pua = new osg::Vec4Array(n);
            for (size_t i = 0; i < n; ++i)
                (*pua)[i] = osg::Vec4(0.0f, puddles->sample((*va)[i].x(), (*va)[i].y()), 0.0f, 1.0f);
            geom->setTexCoordArray(1, pua.get(), osg::Array::BIND_PER_VERTEX);
        }

        osg::Vec4 base = srgbToLinear(color);
        bool perVertexColors = (lotAmp > 1.0001) || (ao != NULL && !ao->empty());
        if (perVertexColors)
        {
            // GT13 lot: flat per triangle (sampled at its centroid), so a block
            // face keeps one pour tone and the joints stay crisp. AO is finer
            // grained and therefore sampled per vertex in the same array.
            osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(n);
            for (size_t i = 0; i + 2 < n; i += 3)
            {
                double cx = ((ox + v[i * 3]) + (ox + v[i * 3 + 3]) + (ox + v[i * 3 + 6])) / 3.0;
                double cy = (-(oz + v[i * 3 + 2]) + -(oz + v[i * 3 + 5]) + -(oz + v[i * 3 + 8])) / 3.0;
                double k = (lotAmp > 1.0001) ? lotScale(cx, cy, 80.0, 11u, lotAmp) : 1.0;
                osg::Vec4 c((float)(base.r() * k), (float)(base.g() * k),
                            (float)(base.b() * k), base.a());
                for (int q = 0; q < 3; ++q)
                {
                    size_t vi = i + q;
                    (*ca)[vi] = ao ? osg::Vec4(c.r(), c.g(), c.b(),
                                               ao->sample((*va)[vi].x(), (*va)[vi].y())) : c;
                }
            }
            geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        }
        else
        {
            osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(1);
            (*ca)[0] = base;
            geom->setColorArray(ca.get(), osg::Array::BIND_OVERALL);
        }
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)n));

        if (texKind > 0)
        {
            osg::StateSet* ss = geom->getOrCreateStateSet();
            ss->setTextureAttributeAndModes(0, getGroundTexture(texKind, false), osg::StateAttribute::ON);
            ss->setTextureAttributeAndModes(3, getGroundTexture(texKind, true), osg::StateAttribute::ON);
        }
        return geom.release();
    }

    // P1.7: geometric micro relief. Only grass/soil/plaza get subdivided and
    // displaced; roads and paving stay flat. The height is sampled in world
    // coordinates and faded to zero near tile edges, so neighbouring tiles
    // cannot crack even when their triangulations differ at the boundary.
    static bool microReliefStyle(const char* name, float& amp)
    {
        if (!strcmp(name, "grass") || !strcmp(name, "grassU")) { amp = 1.0f; return true; }
        if (!strcmp(name, "path")) { amp = 0.65f; return true; }
        if (!strcmp(name, "plaza")) { amp = 0.45f; return true; }
        return false;
    }

    static float microReliefHeight(float wx, float wy, unsigned int seed, float amp)
    {
        float broad = procFbm(wx * 0.075f, wy * 0.075f, seed, 3) - 0.5f;
        float fine = procFbm(wx * 0.42f, wy * 0.42f, seed + 17u, 2) - 0.5f;
        return (broad * 0.10f + fine * 0.035f) * amp;
    }

    static osg::Geometry* makeReliefTriSoup(const float* v, size_t count, const osg::Vec4& color,
                                            double ox, double oz, int texKind, float repeat,
                                            double lotAmp, const GroundAOField* ao,
                                            const PuddleField* puddles,
                                            unsigned int seed, float amp)
    {
        size_t n = count / 3;
        if (n < 3 || repeat <= 0.0f) return NULL;
        struct RVertex { osg::Vec3 p; float lx, lz; };

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec2Array> ua = new osg::Vec2Array;
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
        osg::ref_ptr<osg::Vec4Array> ta = new osg::Vec4Array;
        osg::ref_ptr<osg::Vec4Array> pua = puddles ? new osg::Vec4Array : NULL;
        va->reserve(n * 4); na->reserve(n * 4); ua->reserve(n * 4);
        ca->reserve(n * 4); ta->reserve(n * 4);
        if (pua.get()) pua->reserve(n * 4);

        osg::Vec4 base = srgbToLinear(color);
        auto midpoint = [](const RVertex& a, const RVertex& b)
        {
            RVertex m;
            m.p = (a.p + b.p) * 0.5f; m.lx = (a.lx + b.lx) * 0.5f; m.lz = (a.lz + b.lz) * 0.5f;
            return m;
        };
        auto emit = [&](const RVertex& rv, const osg::Vec3& faceN, const osg::Vec4& triColor)
        {
            float edge = osg::minimum(osg::minimum(rv.lx, 512.0f - rv.lx),
                                      osg::minimum(rv.lz, 512.0f - rv.lz));
            float t = osg::clampBetween(edge / 1.5f, 0.0f, 1.0f);
            float fade = t * t * (3.0f - 2.0f * t);
            float wx = (float)(ox + rv.lx), wy = (float)(-(oz + rv.lz));
            float d = microReliefHeight(wx, wy, seed, amp) * fade;

            osg::Vec3 p = rv.p; p.z() += d;
            float sx = 0.0f, sy = 0.0f;
            if (faceN.z() > 1e-4f)
            { sx = -faceN.x() / faceN.z(); sy = -faceN.y() / faceN.z(); }
            const float e = 0.5f;
            float dx = (microReliefHeight(wx + e, wy, seed, amp) -
                        microReliefHeight(wx - e, wy, seed, amp)) * fade / (2.0f * e);
            float dy = (microReliefHeight(wx, wy + e, seed, amp) -
                        microReliefHeight(wx, wy - e, seed, amp)) * fade / (2.0f * e);
            osg::Vec3 nrm(-(sx + dx), -(sy + dy), 1.0f);
            nrm.normalize();

            va->push_back(p); na->push_back(nrm);
            ua->push_back(osg::Vec2(p.x() / repeat, p.y() / repeat));
            ca->push_back(ao ? osg::Vec4(triColor.r(), triColor.g(), triColor.b(),
                                         ao->sample(p.x(), p.y())) : triColor);
            ta->push_back(osg::Vec4(1.0f, 0.0f, 0.0f, 1.0f));
            if (pua.get()) pua->push_back(osg::Vec4(0.0f, puddles->sample(p.x(), p.y()), 0.0f, 1.0f));
        };

        for (size_t i = 0; i + 2 < n; i += 3)
        {
            RVertex sv[3];
            for (int q = 0; q < 3; ++q)
            {
                float lx = v[i * 3 + q * 3], lz = v[i * 3 + q * 3 + 2];
                sv[q].lx = lx; sv[q].lz = lz;
                sv[q].p.set((float)(ox + lx), (float)(-(oz + lz)), v[i * 3 + q * 3 + 1]);
            }
            osg::Vec3 faceN = (sv[1].p - sv[0].p) ^ (sv[2].p - sv[0].p);
            if (faceN.z() < 0.0f) faceN = -faceN;
            if (faceN.length() > 1e-8f) faceN.normalize(); else faceN.set(0.0f, 0.0f, 1.0f);

            double cx = (sv[0].p.x() + sv[1].p.x() + sv[2].p.x()) / 3.0;
            double cy = (sv[0].p.y() + sv[1].p.y() + sv[2].p.y()) / 3.0;
            float lot = (lotAmp > 1.0001) ? (float)lotScale(cx, cy, 80.0, 11u, lotAmp) : 1.0f;
            osg::Vec4 triColor(base.r() * lot, base.g() * lot, base.b() * lot, base.a());

            float maxEdge2 = 0.0f;
            for (int q = 0; q < 3; ++q)
            {
                const osg::Vec3& a = sv[q].p, &b = sv[(q + 1) % 3].p;
                float dx = a.x() - b.x(), dy = a.y() - b.y();
                maxEdge2 = osg::maximum(maxEdge2, dx * dx + dy * dy);
            }
            if (maxEdge2 > 1.5f * 1.5f)
            {
                RVertex ab = midpoint(sv[0], sv[1]), bc = midpoint(sv[1], sv[2]),
                          ca = midpoint(sv[2], sv[0]);
                emit(sv[0], faceN, triColor); emit(ab, faceN, triColor); emit(ca, faceN, triColor);
                emit(ab, faceN, triColor); emit(sv[1], faceN, triColor); emit(bc, faceN, triColor);
                emit(ca, faceN, triColor); emit(bc, faceN, triColor); emit(sv[2], faceN, triColor);
                emit(ab, faceN, triColor); emit(bc, faceN, triColor); emit(ca, faceN, triColor);
            }
            else
            {
                emit(sv[0], faceN, triColor); emit(sv[1], faceN, triColor); emit(sv[2], faceN, triColor);
            }
        }
        if (va->empty()) return NULL;

        osg::Geometry* geom = newGeometry();
        geom->setVertexArray(va.get()); geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        geom->setTexCoordArray(0, ua.get(), osg::Array::BIND_PER_VERTEX);
        if (pua.get()) geom->setTexCoordArray(1, pua.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        geom->setVertexAttribArray(6, ta.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)va->size()));

        if (texKind > 0)
        {
            osg::StateSet* ss = geom->getOrCreateStateSet();
            ss->setTextureAttributeAndModes(0, getGroundTexture(texKind, false), osg::StateAttribute::ON);
            ss->setTextureAttributeAndModes(3, getGroundTexture(texKind, true), osg::StateAttribute::ON);
        }
        return geom;
    }

    // Ear clipping for a simple ring (input: CCW in the XY plane), returns triangle indices
    static std::vector<unsigned int> triangulateRing(const std::vector<osg::Vec2>& ring)
    {
        std::vector<unsigned int> out;
        size_t n = ring.size();
        if (n < 3) return out;
        std::vector<unsigned int> idx(n);
        for (size_t i = 0; i < n; ++i) idx[i] = (unsigned int)i;

        auto cross = [](const osg::Vec2& a, const osg::Vec2& b, const osg::Vec2& c)
        { return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x()); };
        auto pointInTri = [&ring, &cross](unsigned int a, unsigned int b, unsigned int c, unsigned int p) -> bool
        {
            float d1 = cross(ring[a], ring[b], ring[p]);
            float d2 = cross(ring[b], ring[c], ring[p]);
            float d3 = cross(ring[c], ring[a], ring[p]);
            return (d1 > 0.0f && d2 > 0.0f && d3 > 0.0f) || (d1 < 0.0f && d2 < 0.0f && d3 < 0.0f);
        };

        int guard = 0;
        while (idx.size() > 3 && (guard++) < (int)n * 4)
        {
            bool foundEar = false;
            for (size_t i = 0; i < idx.size(); ++i)
            {
                unsigned int prev = idx[(i + idx.size() - 1) % idx.size()];
                unsigned int curr = idx[i];
                unsigned int next = idx[(i + 1) % idx.size()];
                float area2 = cross(ring[prev], ring[curr], ring[next]);
                if (area2 <= 0.0f) continue;  // reflex or degenerate corner
                bool isEar = true;
                for (size_t j = 0; j < idx.size(); ++j)
                {
                    unsigned int q = idx[j];
                    if (q == prev || q == curr || q == next) continue;
                    if (pointInTri(prev, curr, next, q)) { isEar = false; break; }
                }
                if (!isEar) continue;
                out.push_back(prev); out.push_back(curr); out.push_back(next);
                idx.erase(idx.begin() + i); foundEar = true; break;
            }
            if (!foundEar) break;  // numeric fallback: stop clipping
        }
        if (idx.size() == 3)
        { out.push_back(idx[0]); out.push_back(idx[1]); out.push_back(idx[2]); }
        return out;
    }

    // ---- courtyard holes (bholes) helpers --------------------------------------
    // Ray-crossing point-in-polygon (works for either winding)
    static bool pointInRing(const osg::Vec2& p, const std::vector<osg::Vec2>& ring)
    {
        bool inside = false;
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
        {
            const osg::Vec2& a = ring[i]; const osg::Vec2& b = ring[j];
            if ((a.y() > p.y()) != (b.y() > p.y()) &&
                p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x())
                inside = !inside;
        }
        return inside;
    }

    // Emit a roof triangle, recursing into four sub-triangles when it touches a
    // courtyard (small holes: 48-468 m2, 4-13 vertices). A leaf is dropped when
    // its centroid lies inside a court; depth 3 gives ~2 m boundary precision.
    // Per-vertex material params for the building GBuffer variant:
    //   uv0 = (localU, localV, styleOrMemb, faceKind)
    //   uv1 = (paramA, paramB, paramC, seed)
    // faceKind: 0 wall, 1 roof, 2 court floor, 3 court wall. The world-space
    // XY projection keeps fwidth() meaningful, so thin lines fade with distance.
    struct BuildingVertexData
    {
        std::vector<osg::Vec3> verts; std::vector<osg::Vec3> norms;
        std::vector<osg::Vec4> cols; std::vector<osg::Vec4> uv0s, uv1s;
        void push(const osg::Vec3& p, const osg::Vec3& n, const osg::Vec4& c,
                  const osg::Vec4& u0, const osg::Vec4& u1)
        {
            verts.push_back(p); norms.push_back(n); cols.push_back(c);
            uv0s.push_back(u0); uv1s.push_back(u1);
        }
    };

    // Append an oriented box (axisU/V/W are orthonormal, half* are half-extents)
    // to the building geometry. faceKind=4 marks facade detail so the shader
    // leaves its authored colour alone instead of treating it as wall/roof.
    static void detailBox(BuildingVertexData& data, const osg::Vec3& center,
                          const osg::Vec3& axisU, const osg::Vec3& axisV, const osg::Vec3& axisW,
                          float halfU, float halfV, float halfW, const osg::Vec4& col)
    {
        static const int faces[6][4] =
        { {3,2,1,0}, {6,7,4,5}, {7,3,0,4}, {2,6,5,1}, {7,6,2,3}, {0,1,5,4} };
        static const int corners[8][3] =
        { {-1,-1,-1}, {1,-1,-1}, {1,1,-1}, {-1,1,-1},
          {-1,-1,1}, {1,-1,1}, {1,1,1}, {-1,1,1} };
        static const int tris[6] = { 0, 1, 2, 0, 2, 3 };
        for (int f = 0; f < 6; ++f)
        {
            osg::Vec3 corner[4];
            for (int q = 0; q < 4; ++q)
            {
                const int* c = corners[faces[f][q]];
                corner[q] = center + axisU * (c[0] * halfU)
                                   + axisV * (c[1] * halfV)
                                   + axisW * (c[2] * halfW);
            }
            osg::Vec3 n = (corner[1] - corner[0]) ^ (corner[2] - corner[0]);
            if (n.length() > 1e-8f) n.normalize();
            for (int q = 0; q < 6; ++q)
                data.push(corner[tris[q]], n, col,
                          osg::Vec4(0.0f, 0.0f, 4.0f, 4.0f), osg::Vec4(0.0f,0.0f,0.0f,0.0f));
        }
    }

    static osg::Vec4 roofColor(unsigned int hex)
    {
        return srgbToLinear(osg::Vec4(((hex >> 16) & 255) / 255.0f,
            ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, 1.0f));
    }

    // Cone/cylinder along axisW, base at center, with side faces + top cap.
    static void detailCyl(BuildingVertexData& data, const osg::Vec3& base,
        const osg::Vec3& axisU, const osg::Vec3& axisV, const osg::Vec3& axisW,
        float rTop, float rBottom, float height, int seg, const osg::Vec4& col)
    {
        const osg::Vec4 uv4(0.0f, 0.0f, 4.0f, 4.0f), uv0(0.0f, 0.0f, 0.0f, 0.0f);
        for (int i = 0; i < seg; ++i)
        {
            float a0 = 2.0f * (float)osg::PI * i / seg;
            float a1 = 2.0f * (float)osg::PI * (i + 1) / seg;
            osg::Vec3 b0 = base + axisU * (cosf(a0)*rBottom) + axisV * (sinf(a0)*rBottom);
            osg::Vec3 b1 = base + axisU * (cosf(a1)*rBottom) + axisV * (sinf(a1)*rBottom);
            osg::Vec3 t0 = base + axisW * height + axisU * (cosf(a0)*rTop) + axisV * (sinf(a0)*rTop);
            osg::Vec3 t1 = base + axisW * height + axisU * (cosf(a1)*rTop) + axisV * (sinf(a1)*rTop);
            osg::Vec3 nn = (b1 - b0) ^ (t1 - b0);
            if (nn.length() > 1e-8f) nn.normalize();
            data.push(b0, nn, col, uv4, uv0); data.push(b1, nn, col, uv4, uv0);
            data.push(t1, nn, col, uv4, uv0); data.push(b0, nn, col, uv4, uv0);
            data.push(t1, nn, col, uv4, uv0); data.push(t0, nn, col, uv4, uv0);
            if (rTop > 1e-4f)
            {
                osg::Vec3 tc = base + axisW * height;
                data.push(tc, axisW, col, uv4, uv0);
                data.push(t0, axisW, col, uv4, uv0);
                data.push(t1, axisW, col, uv4, uv0);
            }
        }
    }

    // Rooftop equipment baked into the same building geometry (faceKind=4 keeps
    // the authored vertex colour). Selection follows the client's roofEngine:
    // roofKind bits 5=tank, 6=solar, 7=green; style drives the archetype.
    // Positions use a seeded OBB scatter with a wall setback, so neighbouring
    // buildings get different layouts without any runtime instancing.
    static void emitRoofEquipment(BuildingVertexData& data,
        const std::vector<osg::Vec2>& ring, float topY, unsigned char style,
        unsigned char roofKind, float height, unsigned int bid,
        const osg::Vec2& dirA, const osg::Vec2& dirB)
    {
        if (ring.size() < 3) return;
        float minU = FLT_MAX, maxU = -FLT_MAX, minV = FLT_MAX, maxV = -FLT_MAX;
        for (size_t i = 0; i < ring.size(); ++i)
        {
            float u = ring[i].x()*dirA.x() + ring[i].y()*dirA.y();
            float v = ring[i].x()*dirB.x() + ring[i].y()*dirB.y();
            minU = osg::minimum(minU, u); maxU = osg::maximum(maxU, u);
            minV = osg::minimum(minV, v); maxV = osg::maximum(maxV, v);
        }
        float W = maxU - minU, D = maxV - minV;
        if (W < 7.0f || D < 7.0f) return;
        float area = W * D;
        osg::Vec3 axU(dirA.x(), dirA.y(), 0.0f), axV(dirB.x(), dirB.y(), 0.0f), axW(0.0f, 0.0f, 1.0f);
        auto rr = [bid](unsigned int k) -> float
        {
            unsigned int x = bid*747796405u + k*2891336453u + 1442695041u;
            x ^= x >> 16; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16;
            return (x & 0xFFFFFFu) / float(0x1000000u);
        };
        auto boxAt = [&](float u, float v, float base, float w, float d, float h, const osg::Vec4& c)
        {
            detailBox(data, axU*u + axV*v + axW*(base + h*0.5f), axU, axV, axW,
                      w*0.5f, d*0.5f, h*0.5f, c);
        };
        auto cylAt = [&](float u, float v, float base, float rT, float rB, float h,
                         int seg, const osg::Vec4& c)
        {
            detailCyl(data, axU*u + axV*v + axW*base, axU, axV, axW, rT, rB, h, seg, c);
        };

        osg::Vec4 stone = roofColor(0x8a8478), cap = roofColor(0x726c60);
        osg::Vec4 metal = roofColor(0x9aa0a3), dark = roofColor(0x3a3d40);
        osg::Vec4 ventC = roofColor(0x6f6a5f), rust = roofColor(0x7a5c40);
        osg::Vec4 glass = roofColor(0x2b3a48), brick = roofColor(0x6b4a3a);
        bool green = (roofKind & 0x80) != 0, tank = (roofKind & 0x20) != 0;
        bool solar = (roofKind & 0x40) != 0;

        // Stair bulkhead near a corner — the single most recognisable roof mass.
        if (!green && area > 45.0f)
        {
            int cn = (int)(rr(1)*4.0f) & 3;
            float bu = (cn & 1) ? maxU - 3.0f : minU + 3.0f;
            float bv = (cn & 2) ? maxV - 2.6f : minV + 2.6f;
            float bw = osg::minimum(3.4f, W*0.42f), bd = osg::minimum(2.8f, D*0.42f);
            boxAt(bu, bv, topY, bw, bd, 2.5f, stone);
            boxAt(bu, bv, topY + 2.5f, bw + 0.16f, bd + 0.16f, 0.2f, cap);
            boxAt(bu, bv + bd*0.5f + 0.04f, topY + 0.15f, 0.9f, 0.06f, 1.98f, dark);
        }

        // Water tower (roofKind bit5): 4 legs + barrel + cone cap, ~8 m tall.
        if (tank && !green && height > 12.0f && W > 10.0f && D > 10.0f)
        {
            float tu = minU + W*(0.30f + 0.40f*rr(2));
            float tv = minV + D*(0.30f + 0.40f*rr(3));
            float sc = 0.85f + 0.40f*rr(4);
            for (int sx = -1; sx <= 1; sx += 2)
                for (int sy = -1; sy <= 1; sy += 2)
                    boxAt(tu + sx*1.15f*sc, tv + sy*1.15f*sc, topY,
                          0.15f*sc, 0.15f*sc, 3.2f*sc, dark);
            boxAt(tu, tv, topY + 3.02f*sc, 2.6f*sc, 2.6f*sc, 0.13f*sc, dark);
            cylAt(tu, tv, topY + 3.15f*sc, 1.60f*sc, 1.72f*sc, 3.25f*sc, 12, rust);
            cylAt(tu, tv, topY + 6.40f*sc, 0.12f*sc, 1.82f*sc, 1.50f*sc, 12, roofColor(0x5a4330));
        }

        // Vent pipes: seeded grid scatter, denser on large roofs, sparse on green.
        int ventN = osg::minimum(green ? 5 : 16,
            osg::maximum(2, (int)(area / (green ? 320.0f : 130.0f))));
        for (int i = 0; i < ventN; ++i)
        {
            float u = minU + 1.8f + (W - 3.6f)*rr(10 + i*3);
            float v = minV + 1.8f + (D - 3.6f)*rr(11 + i*3);
            cylAt(u, v, topY, 0.11f, 0.125f, 1.45f, 6, ventC);
            cylAt(u, v, topY + 1.35f, 0.16f, 0.11f, 0.10f, 4, dark);
        }

        // Skylights on large non-green roofs (industrial / big-box archetypes).
        if (!green && area > 260.0f && (style == 7 || style == 12 || style == 13 || area > 500.0f))
        {
            int rows = osg::minimum(3, osg::maximum(1, (int)(D/16.0f)));
            for (int row = 0; row < rows; ++row)
            {
                float v = minV + D*(row + 0.5f)/rows;
                float u = minU + W*0.55f;
                boxAt(u, v, topY, 2.0f, 1.4f, 0.32f, stone);
                boxAt(u, v - 0.34f, topY + 0.32f, 1.94f, 0.8f, 0.06f, glass);
                boxAt(u, v + 0.34f, topY + 0.32f, 1.94f, 0.8f, 0.06f, glass);
                boxAt(u, v, topY + 0.72f, 1.94f, 0.12f, 0.07f, metal);
            }
        }

        // Solar panels (roofKind bit6), only on non-green roofs per the client.
        if (solar && !green && area > 90.0f)
        {
            int cols = osg::minimum(5, osg::maximum(2, (int)(W/4.0f)));
            for (int i = 0; i < cols; ++i)
            {
                float u = minU + W*(i + 0.5f)/cols;
                float v = minV + D*0.72f;
                boxAt(u, v, topY + 0.55f, 3.0f, 1.7f, 0.05f, roofColor(0x16233b));
                boxAt(u, v - 0.6f, topY, 0.07f, 0.07f, 0.55f, metal);
                boxAt(u, v + 0.6f, topY, 0.07f, 0.07f, 0.55f, metal);
            }
        }

        // Masonry chimney on low residential / tenement roofs.
        if (!green && height < 26.0f && style <= 6 && rr(40) < 0.65f)
        {
            float u = minU + W*(0.20f + 0.60f*rr(41));
            float v = minV + D*(0.20f + 0.60f*rr(42));
            boxAt(u, v, topY, 0.9f, 0.6f, 2.1f, brick);
            boxAt(u, v, topY + 2.1f, 1.06f, 0.76f, 0.18f, cap);
            cylAt(u - 0.22f, v, topY + 2.28f, 0.10f, 0.13f, 0.40f, 6, roofColor(0x94604a));
            cylAt(u + 0.22f, v, topY + 2.28f, 0.10f, 0.13f, 0.40f, 6, roofColor(0x94604a));
        }
    }

    static void emitRoofTri(BuildingVertexData& data, float topY, const osg::Vec4& roof,
                            const osg::Vec2& a, const osg::Vec2& b, const osg::Vec2& c,
                            const std::vector<std::vector<osg::Vec2> >& holes, int depth,
                            const osg::Vec2& dirA, const osg::Vec2& dirB,
                            float membId, float style, float seed)
    {
        osg::Vec3 n(0, 0, 1);
        osg::Vec2 tri[3] = { a, b, c };
        if (holes.empty())
        {
            for (int q = 0; q < 3; ++q)
                data.push(osg::Vec3(tri[q].x(), tri[q].y(), topY), n, roof,
                          osg::Vec4(tri[q] * dirA, tri[q] * dirB, membId, 1.0f),
                          osg::Vec4(style, seed, 0.0f, 0.0f));
            return;
        }
        float x0 = osg::minimum(a.x(), osg::minimum(b.x(), c.x()));
        float x1 = osg::maximum(a.x(), osg::maximum(b.x(), c.x()));
        float y0 = osg::minimum(a.y(), osg::minimum(b.y(), c.y()));
        float y1 = osg::maximum(a.y(), osg::maximum(b.y(), c.y()));
        bool near = false;
        for (size_t h = 0; h < holes.size() && !near; ++h)
        {
            const std::vector<osg::Vec2>& hr = holes[h];
            float hx0 = FLT_MAX, hx1 = -FLT_MAX, hy0 = FLT_MAX, hy1 = -FLT_MAX;
            for (size_t k = 0; k < hr.size(); ++k)
            {
                hx0 = osg::minimum(hx0, hr[k].x()); hx1 = osg::maximum(hx1, hr[k].x());
                hy0 = osg::minimum(hy0, hr[k].y()); hy1 = osg::maximum(hy1, hr[k].y());
            }
            if (x0 < hx1 && x1 > hx0 && y0 < hy1 && y1 > hy0) near = true;
        }
        osg::Vec2 mid((a.x()+b.x()+c.x())/3.0f, (a.y()+b.y()+c.y())/3.0f);
        bool inside = false;
        for (size_t h = 0; h < holes.size() && !inside; ++h)
            inside = pointInRing(mid, holes[h]);
        if (inside) return;
        if (!near || depth <= 0)
        {
            for (int q = 0; q < 3; ++q)
                data.push(osg::Vec3(tri[q].x(), tri[q].y(), topY), n, roof,
                          osg::Vec4(tri[q] * dirA, tri[q] * dirB, membId, 1.0f),
                          osg::Vec4(style, seed, 0.0f, 0.0f));
            return;
        }
        osg::Vec2 ab((a.x()+b.x())*0.5f, (a.y()+b.y())*0.5f);
        osg::Vec2 bc((b.x()+c.x())*0.5f, (b.y()+c.y())*0.5f);
        osg::Vec2 ca((c.x()+a.x())*0.5f, (c.y()+a.y())*0.5f);
        emitRoofTri(data, topY, roof, a, ab, ca, holes, depth-1, dirA, dirB, membId, style, seed);
        emitRoofTri(data, topY, roof, ab, b, bc, holes, depth-1, dirA, dirB, membId, style, seed);
        emitRoofTri(data, topY, roof, ca, bc, c, holes, depth-1, dirA, dirB, membId, style, seed);
        emitRoofTri(data, topY, roof, ab, bc, ca, holes, depth-1, dirA, dirB, membId, style, seed);
    }

    // Extruded buildings from bldg (44B) records over bldgXZ footprint rings.
    // Record layout (tiledata.js buildingsOf): u32 start | u16 len | i16 landmarkId |
    // f32 baseY, height | u8 floors, style, r, g, b, roofKind, flags, lit |
    // f32 floorH, winW, storeH | u32 blind | u16 area | u8 colorVar, frontIdx.
    static osg::Geometry* makeBuildings(const Tile& tile)
    {
        size_t xzCount = 0; const float* xz = tile.data<float>("bldgXZ", xzCount);
        size_t metaCount = 0; const unsigned char* meta = tile.data<unsigned char>("bldg", metaCount);
        if (!xz || !meta) return NULL;
        const size_t bldgCount = metaCount / 44;
        const double ox = tile.origin[0], oz = tile.origin[1];

        // CY12 bholes: 12B {parentBldg:u32, start:u32, len:u16, flags:u8, area:u8}
        // The court rings live in bldgXZ right after the parent's outer ring.
        // Rings arrive CW (opposite the outer ring) so their walls face inward.
        size_t bhCount = 0; const unsigned char* bh = tile.data<unsigned char>("bholes", bhCount);
        std::map<size_t, std::vector<std::vector<osg::Vec2> > > courtMap;
        if (bh && bhCount >= 12)
            for (size_t i = 0; i < bhCount / 12; ++i)
            {
                const unsigned char* h = bh + i * 12;
                size_t parent = readU32LE(h), start = readU32LE(h + 4);
                unsigned int hlen = (unsigned int)h[8] | ((unsigned int)h[9] << 8);
                if (parent >= bldgCount || hlen < 3 || start * 2 + (size_t)hlen * 2 > xzCount) continue;
                std::vector<osg::Vec2> hr(hlen);
                for (unsigned int k = 0; k < hlen; ++k)
                    hr[k] = osg::Vec2((float)ox + xz[((size_t)start + k) * 2],
                                      (float)(-(oz + xz[((size_t)start + k) * 2 + 1])));
                courtMap[parent].push_back(hr);
            }

        BuildingVertexData data;
        data.verts.reserve(256); data.norms.reserve(256); data.cols.reserve(256);
        for (size_t b = 0; b < bldgCount; ++b)
        {
            const unsigned char* rec = meta + b * 44;
            unsigned int start = readU32LE(rec);
            unsigned int len = (unsigned int)rec[4] | ((unsigned int)rec[5] << 8);
            short lmId = (short)((unsigned int)rec[6] | ((unsigned int)rec[7] << 8));
            // Positive landmark ids are 'replace': the ordinary extrusion must
            // yield to the landmark mesh, otherwise the custom silhouette is
            // hidden inside the tile massing. Negative ids are 'decorate'.
            if (lmId > 0 && osgVerse::Ctl1ShaderManager::instance()->isLandmarksEnabled())
                continue;
            float baseY = *(const float*)(rec + 8);
            float height = *(const float*)(rec + 12);
            // sRGB wall color -> linear albedo before the baked shading multiply
            float r = srgbToLinear(rec[18] / 255.0f);
            float g = srgbToLinear(rec[19] / 255.0f);
            float bb = srgbToLinear(rec[20] / 255.0f);
            if (len < 3 || height <= 0.0f || start * 2 + (size_t)len * 2 > xzCount) continue;
            float topY = baseY + height;

            // Facade/roof material params from the 44B record. roofKind packs
            // shape (bits0-2), membrane (bits3-4), tank/solar/green (bits5-7).
            unsigned char style = rec[17], roofKind = rec[21];
            float floorH = *(const float*)(rec + 24);
            float winW = *(const float*)(rec + 28);
            float seed = (float)b * 7.31f + rec[43] * 0.11f;
            if (floorH < 2.0f || floorH > 8.0f) floorH = 3.2f;
            if (winW < 1.0f || winW > 12.0f) winW = 2.6f;
            int memb = (roofKind >> 3) & 3;  // 0 silver, 1 tar, 2 gravel, 3 pavers
            float membId = (roofKind & 0x80) ? 5.0f : (float)(memb + 1);
            if ((roofKind & 7) == 3) membId = 6.0f;  // steep slate hip
            std::vector<osg::Vec2> ring(len);
            for (unsigned int k = 0; k < len; ++k)
                ring[k] = osg::Vec2((float)ox + xz[((size_t)start + k) * 2],
                                    (float)(-(oz + xz[((size_t)start + k) * 2 + 1])));

            // ensure CCW winding (shoelace > 0) for outward walls and top faces
            float area2 = 0.0f;
            for (unsigned int k = 0; k < len; ++k)
            {
                const osg::Vec2& a = ring[k], &bq = ring[(k + 1) % len];
                area2 += a.x() * bq.y() - bq.x() * a.y();
            }
            if (area2 < 0.0f) std::reverse(ring.begin(), ring.end());

            // App-registered replacement landmarks (see Ctl1BuildingFilter.h):
            // a small structure a scene layer rebuilds by hand is dropped here
            {
                osg::Vec2 c(0.0f, 0.0f);
                for (unsigned int k = 0; k < len; ++k) c += ring[k];
                c /= (float)len;
                if (osgVerse::Ctl1BuildingFilter::shouldSkip(c.x(), c.y(), height,
                                                            fabsf(area2) * 0.5f))
                    continue;
            }

            // layers that dress real frontages (the Times Square billboards)
            // need the records themselves; the collector keeps the ones inside
            // the regions the app registered
            osgVerse::Ctl1BuildingCollector::collect(ring, baseY, height, rec[17], rec[43] / 255.0f);

            // Longest edge defines the roof's local frame (matches the client's
            // roofFrame so seams run along the building, not world X).
            osg::Vec2 dirA(1.0f, 0.0f), dirB(0.0f, 1.0f);
            {
                float best = -1.0f;
                for (unsigned int k = 0; k < len; ++k)
                {
                    osg::Vec2 e2 = ring[(k + 1) % len] - ring[k];
                    float l2 = e2.length2();
                    if (l2 > best) { best = l2; dirA = e2; dirA.normalize(); }
                }
                dirB.set(-dirA.y(), dirA.x());
            }

            // walls: one quad per edge with the baked sun shading of the client
            for (unsigned int k = 0; k < len; ++k)
            {
                const osg::Vec2& a = ring[k], &bq = ring[(k + 1) % len];
                osg::Vec2 e = bq - a; float el = e.length(); if (el < 1e-6f) continue;
                osg::Vec3 nrm(e.y() / el, -e.x() / el, 0.0f);
                float shade = 0.62f + 0.38f * osg::maximum(0.0f, nrm.x() * 0.7f - nrm.y() * 0.3f);
                osg::Vec3 pa(a.x(), a.y(), baseY), pb(bq.x(), bq.y(), baseY);
                osg::Vec3 ta2(a.x(), a.y(), topY), tb2(bq.x(), bq.y(), topY);
                osg::Vec3 v[6] = { pa, pb, tb2, pa, tb2, ta2 };
                osg::Vec4 col(r * shade, g * shade, bb * shade, 1.0f);
                // uv0=(along-wall metres, world Y, style, 0=wall);
                // uv1=(winW, floorH, wallLen, seed)
                float u[6] = { 0.0f, el, el, 0.0f, el, 0.0f };
                float yv[6] = { baseY, baseY, topY, baseY, topY, topY };
                for (int q = 0; q < 6; ++q)
                    data.push(v[q], nrm, col, osg::Vec4(u[q], yv[q], (float)style, 0.0f),
                              osg::Vec4(winW, floorH, el, seed));

                // ---- facade detail layer ------------------------------------
                if (osgVerse::Ctl1ShaderManager::instance()->isBuildingDetail())
                {
                // Local frame: axisU along the wall, axisV outward, axisW up.
                osg::Vec3 axisU(e.x() / el, e.y() / el, 0.0f);
                osg::Vec3 axisV = nrm, axisW(0.0f, 0.0f, 1.0f);
                osg::Vec3 mid = (pa + tb2) * 0.5f;
                osg::Vec4 stone = srgbToLinear(osg::Vec4(0.78f, 0.75f, 0.70f, 1.0f));
                osg::Vec4 metalD = srgbToLinear(osg::Vec4(0.22f, 0.24f, 0.26f, 1.0f));
                osg::Vec4 acCol = srgbToLinear(osg::Vec4(0.72f, 0.72f, 0.70f, 1.0f));
                unsigned int whash = (unsigned int)(b * 131u + k * 17u + 7u);

                // Cornice: two projecting bands just below the roof (FD14 layers)
                // — this is what breaks the "plain box" silhouette from the street.
                detailBox(data, osg::Vec3(mid.x(), mid.y(), topY - 0.16f),
                          axisU, axisV, axisW, el * 0.5f, 0.09f, 0.07f, stone);
                detailBox(data, osg::Vec3(mid.x(), mid.y(), topY - 0.04f),
                          axisU, axisV, axisW, el * 0.5f, 0.15f, 0.06f, stone);
                // Parapet cap on the top edge, slightly taller for tall buildings
                if (height > 14.0f)
                    detailBox(data, osg::Vec3(mid.x(), mid.y(), topY + 0.28f),
                              axisU, axisV, axisW, el * 0.5f, 0.12f, 0.11f, stone);

                // Window sills + lintels: one per floor per bay. The bay layout
                // matches ctlBWin() in the shader (sideM = (wallLen-bayN*winW)/2).
                float bayN = osg::maximum(1.0f, floorf((el - 0.44f) / winW));
                float sideM = (el - bayN * winW) * 0.5f;
                int floorsN = (int)floorf(height / floorH);
                for (int fl = 0; fl < floorsN && fl < 24; ++fl)
                {
                    float fy = baseY + (fl + 0.28f) * floorH;
                    for (int bay = 0; bay < (int)bayN && bay < 40; ++bay)
                    {
                        float u = sideM + (bay + 0.5f) * winW;
                        osg::Vec3 wp = osg::Vec3(a.x(), a.y(), 0.0f) + axisU * u + axisW * fy;
                        unsigned int ch = whash + (unsigned int)(fl * 71 + bay * 13);
                        // sill projects 0.045 m (FAC8-calibrated value)
                        detailBox(data, wp + axisV * 0.10f - axisW * 0.42f * floorH * 0.10f,
                                  axisU, axisV, axisW, winW * 0.34f, 0.09f, 0.035f, stone);
                        // window AC: ~28% of bays on residential styles
                        if ((style < 8 || style > 12) && (ch % 100u) < 28u)
                            detailBox(data, wp + axisV * 0.22f - axisW * 0.30f * floorH * 0.10f,
                                      axisU, axisV, axisW, 0.24f, 0.18f, 0.16f, acCol);
                    }
                    // String course every 6 floors (mid-rise only)
                    if (fl > 0 && fl % 6 == 0 && height > 20.0f)
                        detailBox(data, osg::Vec3(mid.x(), mid.y(), baseY + fl * floorH),
                                  axisU, axisV, axisW, el * 0.5f, 0.07f, 0.045f, stone);
                }

                // Fire escape: zig-zag iron landings on tenement styles
                if ((style == 1 || style == 2 || style == 6) && el > 6.0f && (whash & 3u) != 0)
                {
                    int escapeFloors = osg::minimum(floorsN, 6);
                    float eu = el * 0.65f;
                    for (int fl = 1; fl < escapeFloors; ++fl)
                    {
                        osg::Vec3 lp = osg::Vec3(a.x(), a.y(), 0.0f) + axisU * eu
                                    + axisW * (baseY + fl * floorH + 0.15f);
                        detailBox(data, lp + axisV * 0.34f, axisU, axisV, axisW,
                                  winW * 0.55f, 0.32f, 0.035f, metalD);
                        // railing posts
                        detailBox(data, lp + axisV * 0.64f + axisW * 0.42f,
                                  axisU, axisV, axisW, winW * 0.55f, 0.025f, 0.025f, metalD);
                    }
                }

                }  // facade detail layer
            }

            // top face (roof). The shader now supplies the membrane pattern and
            // its own tone, so keep the base colour readable instead of the old
            // flat 0.5x that rendered nearly black after sRGB->linear decoding.
            std::vector<unsigned int> tris = triangulateRing(ring);
            osg::Vec4 roof(r * 0.82f, g * 0.82f, bb * 0.82f, 1.0f);
            std::vector<std::vector<osg::Vec2> > holes;
            std::map<size_t, std::vector<std::vector<osg::Vec2> > >::iterator hit = courtMap.find(b);
            if (hit != courtMap.end()) holes = hit->second;
            for (size_t k = 0; k + 2 < tris.size(); k += 3)
            {
                const osg::Vec2& a = ring[tris[k]];
                const osg::Vec2& bq = ring[tris[k + 1]];
                const osg::Vec2& c = ring[tris[k + 2]];
                emitRoofTri(data, topY, roof, a, bq, c, holes, 3, dirA, dirB, membId, (float)style, seed);
            }

            // Rooftop equipment (V3): bulkhead / water tower / vents / skylights /
            // solar / chimney. Shares the same draw call and the detail-layer A/B
            // switch, and only goes on near tiles (makeBuildings is near-only).
            if (osgVerse::Ctl1ShaderManager::instance()->isBuildingDetail())
                emitRoofEquipment(data, ring, topY, style, roofKind, height,
                                  (unsigned int)b, dirA, dirB);

            // Courtyard walls: the ring is CW, so (e.y, -e.x) points INTO the
            // court; the court floor sits just above the building's base so a
            // bird's-eye view sees a real sunken light well, not a hole to sky.
            for (size_t h = 0; h < holes.size(); ++h)
            {
                const std::vector<osg::Vec2>& hr = holes[h];
                for (size_t k = 0; k < hr.size(); ++k)
                {
                    const osg::Vec2& a = hr[k]; const osg::Vec2& bq = hr[(k + 1) % hr.size()];
                    osg::Vec2 e = bq - a; float el = e.length(); if (el < 1e-6f) continue;
                    osg::Vec3 nrm(e.y() / el, -e.x() / el, 0.0f);
                    float shade = 0.45f + 0.18f * osg::maximum(0.0f, nrm.x()*0.7f - nrm.y()*0.3f);
                    osg::Vec4 col(r * shade, g * shade, bb * shade, 1.0f);
                    osg::Vec3 v[6] = { osg::Vec3(a.x(),a.y(),baseY), osg::Vec3(bq.x(),bq.y(),baseY),
                                       osg::Vec3(bq.x(),bq.y(),topY), osg::Vec3(a.x(),a.y(),baseY),
                                       osg::Vec3(bq.x(),bq.y(),topY), osg::Vec3(a.x(),a.y(),topY) };
                    float u[6] = { 0.0f, el, el, 0.0f, el, 0.0f };
                    float yv[6] = { baseY, baseY, topY, baseY, topY, topY };
                    for (int q = 0; q < 6; ++q)
                        data.push(v[q], nrm, col, osg::Vec4(u[q], yv[q], (float)style, 3.0f),
                                  osg::Vec4(winW, floorH, el, seed));
                }
                // floor: reverse the CW ring so the triangulated face points up
                std::vector<osg::Vec2> floorRing(hr.rbegin(), hr.rend());
                std::vector<unsigned int> fl = triangulateRing(floorRing);
                osg::Vec4 floorCol = srgbToLinear(osg::Vec4(0.30f, 0.30f, 0.27f, 1.0f));
                for (size_t k = 0; k + 2 < fl.size(); k += 3)
                {
                    const osg::Vec2& a = floorRing[fl[k]];
                    const osg::Vec2& bq = floorRing[fl[k + 1]];
                    const osg::Vec2& c = floorRing[fl[k + 2]];
                    osg::Vec2 xy[3] = { a, bq, c };
                    osg::Vec3 nrm(0, 0, 1), v[3] = { osg::Vec3(a.x(),a.y(),baseY + 0.15f),
                                                   osg::Vec3(bq.x(),bq.y(),baseY + 0.15f),
                                                   osg::Vec3(c.x(),c.y(),baseY + 0.15f) };
                    for (int q = 0; q < 3; ++q)
                        data.push(v[q], nrm, floorCol,
                                  osg::Vec4(xy[q].x(), xy[q].y(), 0.0f, 2.0f),
                                  osg::Vec4(0.0f, 0.0f, 0.0f, seed));
                }
            }
            // base face omitted (invisible from above)
        }

        if (data.verts.empty()) return NULL;
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        geom->setVertexArray(new osg::Vec3Array(data.verts.begin(), data.verts.end()));
        geom->setNormalArray(new osg::Vec3Array(data.norms.begin(), data.norms.end()),
                             osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(new osg::Vec4Array(data.cols.begin(), data.cols.end()),
                            osg::Array::BIND_PER_VERTEX);
        geom->setTexCoordArray(0, new osg::Vec4Array(data.uv0s.begin(), data.uv0s.end()));
        geom->setTexCoordArray(1, new osg::Vec4Array(data.uv1s.begin(), data.uv1s.end()));
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)data.verts.size()));
        return geom.release();
    }

    // ---- street furniture (furn: 20B records) ----------------------------------
    // The client instanced these from elaborate pools (a 1250-card tree etc.).
    // We bake a compact low-poly prototype of each common kind into one merged
    // Geometry per tile: ~500 records * ~60 vertices stays far below the cost
    // of the buildings, needs no Pipeline instancing switch and no shader work.
    // Record: u8 kind, u8 p0/p1/p2, f32 x/y/z (tile-local, y absolute), f32 rot.
    struct FurnVertex { osg::Vec3 p, n; osg::Vec4 c; };

    // A pair of crossed leaf cards around a vertical axis (double-sided quads
    // with per-card shaded colours). Cheap stand-in for the client's alpha-test
    // leaf atlas: adds silhouette break-up and light/dark variation without a
    // new texture unit or shader variant.
    static void furnLeafCards(std::vector<FurnVertex>& v, float cx, float cy, float cz,
                              float radius, float halfH, unsigned int seed, const osg::Vec4& baseCol)
    {
        for (int card = 0; card < 2; ++card)
        {
            float a = (float)seed * 0.017f + card * 0.785398f;
            float dx = cosf(a), dy = sinf(a);
            osg::Vec3 axis(dx, dy, 0.0f);
            osg::Vec3 n(-dy, dx, 0.0f);
            osg::Vec4 c = baseCol * (card ? 0.82f : 1.12f);
            c.a() = 1.0f;
            osg::Vec3 p[4] = {
                osg::Vec3(cx - axis.x()*radius, cy - axis.y()*radius, cz - halfH),
                osg::Vec3(cx + axis.x()*radius, cy + axis.y()*radius, cz - halfH),
                osg::Vec3(cx + axis.x()*radius*0.8f, cy + axis.y()*radius*0.8f, cz + halfH),
                osg::Vec3(cx - axis.x()*radius*0.8f, cy - axis.y()*radius*0.8f, cz + halfH) };
            v.push_back({p[0], n, c}); v.push_back({p[1], n, c}); v.push_back({p[2], n, c});
            v.push_back({p[0], n, c}); v.push_back({p[2], n, c}); v.push_back({p[3], n, c});
            osg::Vec3 nn = -n;
            v.push_back({p[2], nn, c}); v.push_back({p[1], nn, c}); v.push_back({p[0], nn, c});
            v.push_back({p[3], nn, c}); v.push_back({p[2], nn, c}); v.push_back({p[0], nn, c});
        }
    }

    static void furnBox(std::vector<FurnVertex>& v, float cx, float cy, float cz,
                        float sx, float sy, float sz, const osg::Vec4& col)
    {
        // CCW seen from outside (cross of the first three points faces out)
        static const int faces[6][4] =
        { {3,2,1,0}, {6,7,4,5}, {7,3,0,4}, {2,6,5,1}, {7,6,2,3}, {0,1,5,4} };
        static const osg::Vec3 corners[8] =
        { osg::Vec3(-1,-1,-1), osg::Vec3(1,-1,-1), osg::Vec3(1,1,-1), osg::Vec3(-1,1,-1),
          osg::Vec3(-1,-1,1), osg::Vec3(1,-1,1), osg::Vec3(1,1,1), osg::Vec3(-1,1,1) };
        for (int f = 0; f < 6; ++f)
        {
            osg::Vec3 a = corners[faces[f][0]], b = corners[faces[f][1]], c = corners[faces[f][2]];
            osg::Vec3 n = (b - a) ^ (c - a); n.normalize();
            float shade = 0.78f + 0.22f * fabsf(n.x() * 0.6f + n.y() * 0.8f);
            static const int tri[6] = { 0, 1, 2, 0, 2, 3 };
            for (int q = 0; q < 6; ++q)
            {
                const osg::Vec3& p = corners[faces[f][tri[q]]];
                v.push_back({ osg::Vec3(cx + p.x()*sx*0.5f, cy + p.y()*sy*0.5f, cz + p.z()*sz*0.5f), n,
                              osg::Vec4(col.r()*shade, col.g()*shade, col.b()*shade, 1.0f) });
            }
        }
    }

    static void furnCyl(std::vector<FurnVertex>& v, float cx, float cy, float cz,
                        float radius, float height, const osg::Vec4& col, int seg = 8)
    {
        for (int i = 0; i < seg; ++i)
        {
            float a0 = 2.0f * (float)osg::PI * i / seg, a1 = 2.0f * (float)osg::PI * (i+1) / seg;
            float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
            osg::Vec3 p[4] = {
                osg::Vec3(cx+c0*radius, cy+s0*radius, cz), osg::Vec3(cx+c1*radius, cy+s1*radius, cz),
                osg::Vec3(cx+c1*radius, cy+s1*radius, cz+height), osg::Vec3(cx+c0*radius, cy+s0*radius, cz+height) };
            osg::Vec3 n(c0+c1, s0+s1, 0.0f); if (n.length() > 1e-6f) n.normalize(); else n.set(1,0,0);
            int idx[6] = {0,1,2,0,2,3};
            for (int q = 0; q < 6; ++q)
                v.push_back({ p[idx[q]], n, col });
        }
    }

    static void furnCone(std::vector<FurnVertex>& v, float cx, float cy, float cz,
                         float r0, float r1, float height, const osg::Vec4& col, int seg = 8)
    {
        for (int i = 0; i < seg; ++i)
        {
            float a0 = 2.0f * (float)osg::PI * i / seg, a1 = 2.0f * (float)osg::PI * (i+1) / seg;
            float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
            osg::Vec3 p[6] = {
                osg::Vec3(cx+c0*r0, cy+s0*r0, cz), osg::Vec3(cx+c1*r0, cy+s1*r0, cz),
                osg::Vec3(cx+c1*r1, cy+s1*r1, cz+height),
                osg::Vec3(cx+c0*r0, cy+s0*r0, cz), osg::Vec3(cx+c1*r1, cy+s1*r1, cz+height),
                osg::Vec3(cx+c0*r1, cy+s0*r1, cz+height) };
            osg::Vec3 n(c0+c1, s0+s1, (r0-r1)/height); if (n.length() > 1e-6f) n.normalize(); else n.set(1,0,0);
            for (int q = 0; q < 6; ++q) v.push_back({ p[q], n, col });
        }
    }

    // Build one prototype into local space (metres, base at Z=0). p0/p1/p2
    // are the compiled style/dbh/flags, used for the tree's species height.
    static void furnPrototype(int kind, unsigned char p0, unsigned char p1, unsigned char p2,
                              std::vector<FurnVertex>& p)
    {
        // These are display-referred (sRGB) references, not linear values: the
        // deferred G-Buffer gamma-decodes vertex colours in the lighting pass
        // (albedo = pow(diffuse, 2.2)), so converting them to linear here as
        // well squared the curve and turned every tree crown and lamp post black.
        const osg::Vec4 bark = osg::Vec4(0.34f, 0.28f, 0.20f, 1.0f);
        const osg::Vec4 leaf = osg::Vec4(0.24f + (p0 % 5) * 0.015f,
                                         0.35f + (p0 % 3) * 0.015f, 0.16f, 1.0f);
        const osg::Vec4 metal = osg::Vec4(0.45f, 0.47f, 0.48f, 1.0f);
        const osg::Vec4 dark = osg::Vec4(0.16f, 0.17f, 0.17f, 1.0f);
        const osg::Vec4 red = osg::Vec4(0.62f, 0.13f, 0.10f, 1.0f);
        const osg::Vec4 yellow = osg::Vec4(0.78f, 0.63f, 0.16f, 1.0f);
        switch (kind)
        {
        case 1: // TREE: trunk + two tapered crown tiers; species/flags set height
            {
                float h = 9.0f + (p0 % 6) * 0.7f + (p1 > 20 ? 1.2f : 0.0f);
                if (p2 & 2) h *= 0.78f;  // backyard volunteers are smaller
                float crown = h * 0.40f;
                furnCyl(p, 0, 0, 0, 0.22f, h * 0.72f, bark, 7);
                furnCone(p, 0, 0, h*0.22f, crown*0.45f, crown*0.95f, h*0.26f, leaf, 9);
                furnCone(p, 0, 0, h*0.44f, crown*0.95f, crown*0.78f, h*0.22f, leaf, 9);
                furnCone(p, 0, 0, h*0.62f, crown*0.78f, crown*0.20f, h*0.25f, leaf, 9);
                // Leaf cards (V4): crossed quads at each crown tier add
                // silhouette break-up and light/dark flecks on the crown shell.
                if (osgVerse::Ctl1ShaderManager::instance()->isBuildingDetail())
                {
                    unsigned int ls = (unsigned int)(p0)*131u + (unsigned int)(p1)*17u + (unsigned int)(p2);
                    furnLeafCards(p, 0, 0, h*0.30f, crown*0.80f, h*0.075f, ls, leaf);
                    furnLeafCards(p, 0, 0, h*0.52f, crown*0.74f, h*0.070f, ls+7, leaf);
                    furnLeafCards(p, 0, 0, h*0.70f, crown*0.48f, h*0.060f, ls+13, leaf);
                }
            }
            break;
        case 2: case 3: // LAMP_COBRA / CROOK: pole + arm + head
            furnCyl(p, 0, 0, 0, 0.10f, 7.5f, metal, 8);
            furnBox(p, 0.65f, 0, 7.5f, 1.3f, 0.14f, 0.12f, metal);
            furnBox(p, 1.25f, 0, 7.36f, 0.65f, 0.30f, 0.16f, yellow);
            break;
        case 4: // HYDRANT
            furnCyl(p, 0, 0, 0, 0.16f, 0.75f, red, 8);
            furnCyl(p, 0, 0, 0.62f, 0.19f, 0.12f, red, 8);
            furnBox(p, 0.22f, 0, 0.55f, 0.28f, 0.10f, 0.10f, metal);
            break;
        case 5: case 6: // SIGNAL_MAST / PED: mast + dark housing; the animated
                        // lens faces are drawn by valdrada_dynamic from Ctl1Signals
            furnCyl(p, 0, 0, 0, 0.09f, 6.0f, dark, 7);
            furnBox(p, 0.5f, 0, 5.6f, 1.0f, 0.10f, 0.10f, dark);
            furnBox(p, 1.0f, 0, 4.7f, 0.36f, 0.30f, 1.0f, dark);
            break;
        case 16: // AWNING: a shop canopy slab
            furnBox(p, 0.55f, 0, 3.0f, 1.5f, 0.9f, 0.10f, red);
            furnBox(p, 1.25f, 0, 2.85f, 0.10f, 0.9f, 0.30f, metal);
            break;
        case 17: // BIKE_RACK: U-shaped hoop (two posts + bar)
            furnCyl(p, -0.4f, 0, 0, 0.04f, 0.9f, metal, 6);
            furnCyl(p, 0.4f, 0, 0, 0.04f, 0.9f, metal, 6);
            furnBox(p, 0, 0, 0.9f, 0.8f, 0.08f, 0.08f, metal);
            break;
        case 20: // STOOP: brownstone steps + rail
            for (int s = 0; s < 4; ++s)
                furnBox(p, 0.45f*s, 0, 0.16f*s, 0.45f, 1.6f, 0.16f, srgbToLinear(osg::Vec4(0.55f,0.51f,0.46f,1.0f)));
            furnCyl(p, 0.9f, -0.7f, 0.65f, 0.035f, 0.8f, dark, 6);
            furnCyl(p, 0.9f, 0.7f, 0.65f, 0.035f, 0.8f, dark, 6);
            break;
        case 21: // FIRE_ESCAPE: thin landing stack against a facade
            for (int f = 0; f < 4; ++f)
            {
                furnBox(p, 0.55f, 0, 3.0f + f*3.1f, 1.1f, 0.65f, 0.07f, dark);
                furnCyl(p, 1.05f, -0.3f, 3.4f + f*3.1f, 0.025f, 0.85f, dark, 5);
                furnCyl(p, 1.05f, 0.3f, 3.4f + f*3.1f, 0.025f, 0.85f, dark, 5);
            }
            break;
        case 26: // STANDPIPE
            furnCyl(p, 0, 0, 0, 0.10f, 7.0f, red, 7);
            furnBox(p, 0.35f, 0, 6.6f, 0.7f, 0.10f, 0.10f, red);
            break;
        case 33: // viaduct pier: a stout concrete column
            furnCyl(p, 0, 0, 0, 0.75f, 8.5f, srgbToLinear(osg::Vec4(0.55f,0.54f,0.50f,1.0f)), 10);
            break;
        case 34: // sign pole + a rectangular blade
            furnCyl(p, 0, 0, 0, 0.055f, 3.6f, metal, 7);
            furnBox(p, 0.38f, 0, 3.3f, 0.75f, 0.08f, 0.55f, srgbToLinear(osg::Vec4(0.10f,0.30f,0.55f,1.0f)));
            break;
        case 7: // STREET_SIGN
            furnCyl(p, 0, 0, 0, 0.045f, 3.2f, metal, 6);
            furnBox(p, 0.35f, 0, 3.0f, 0.7f, 0.06f, 0.45f, srgbToLinear(osg::Vec4(0.10f,0.32f,0.58f,1.0f)));
            break;
        case 8: case 9: case 36: // LITTER / MAILBOX / newsbox
            furnBox(p, 0, 0, 0.55f, 0.5f, 0.4f, 1.1f, (kind == 8) ? dark : srgbToLinear(osg::Vec4(0.20f,0.35f,0.22f,1.0f)));
            break;
        default: // small props: a generic knee-high box
            furnBox(p, 0, 0, 0.4f, 0.5f, 0.5f, 0.8f, metal);
            break;
        }
    }

    struct FurnInstance
    {
        osg::Vec3 translation, scale;
        osg::Vec4 rotation;
        FurnInstance() : scale(1.0f, 1.0f, 1.0f), rotation(0.0f, 0.0f, 0.0f, 1.0f) {}
    };

    static std::vector<osg::Geometry*> makeFurniture(const Tile& tile)
    {
        std::vector<osg::Geometry*> result;
        size_t count = 0; const unsigned char* rec = tile.data<unsigned char>("furn", count);
        if (!rec || count < 20) return result;
        const size_t n = count / 20;
        const double ox = tile.origin[0], oz = tile.origin[1];

        // Hand the signal masts/pedestrian signals to the dynamic layer so its
        // lamps can follow the shared 40 s phase clock, and collect the street
        // lamps for the night glow layer.
        {
            std::vector<osgVerse::Ctl1SignalRecord> sigs;
            std::vector<osgVerse::Ctl1LampRecord> lamps;
            for (size_t i = 0; i < n; ++i)
            {
                const unsigned char* p = rec + i * 20;
                float x = *(const float*)(p + 4), y = *(const float*)(p + 8), z = *(const float*)(p + 12);
                float rot = *(const float*)(p + 16);
                if (p[0] == 5 || p[0] == 6)
                {
                    osgVerse::Ctl1SignalRecord s;
                    s.pos.set((float)ox + x, -(float)oz - z, y);
                    s.rot = rot; s.kind = p[0]; s.p0 = p[1];
                    sigs.push_back(s);
                }
                else if (p[0] == 2 || p[0] == 3)
                {
                    osgVerse::Ctl1LampRecord l;
                    l.pos.set((float)ox + x, -(float)oz - z, y);
                    l.rot = rot; l.kind = p[0];
                    lamps.push_back(l);
                }
            }
            unsigned int tileId = (unsigned int)(tile.tx * 10000 + tile.tz);
            osgVerse::Ctl1SignalManager::instance()->addSegment(tileId, sigs);
            osgVerse::Ctl1LampManager::instance()->addSegment(tileId, lamps);
        }

        osgVerse::InstancingData* inst =
            osgVerse::InstancingData::get();
        int slots[3] = { inst ? inst->getSlot(0) : -1,
                         inst ? inst->getSlot(1) : -1,
                         inst ? inst->getSlot(2) : -1 };
        // InstancingData lives in the shared readerwriter library, so the host
        // application and this reader observe the same singleton
        bool instanced = slots[0] >= 0 && slots[1] >= 0 && slots[2] >= 0;
        std::map<unsigned int, std::vector<FurnInstance> > groups;
        if (instanced)
        {
            for (size_t i = 0; i < n; ++i)
            {
                const unsigned char* p = rec + i * 20;
                unsigned int key = ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
                                   ((unsigned int)p[2] << 8) | (unsigned int)p[3];
                FurnInstance ins;
                float x = *(const float*)(p + 4), y = *(const float*)(p + 8), z = *(const float*)(p + 12);
                float rot = *(const float*)(p + 16);
                ins.translation.set((float)ox + x, -(float)oz - z, y);
                ins.rotation.set(0.0f, 0.0f, sinf(rot * 0.5f), cosf(rot * 0.5f));
                groups[key].push_back(ins);
            }
        }

        if (instanced)
        {
            static osg::ref_ptr<FurnInstanceDivisorCallback> s_callback;
            if (!s_callback.valid())
            {
                s_callback = new FurnInstanceDivisorCallback;
                for (int k = 0; k < 3; ++k) s_callback->addSlot((unsigned int)slots[k]);
            }
            for (std::map<unsigned int, std::vector<FurnInstance> >::iterator it = groups.begin();
                 it != groups.end(); ++it)
            {
                const std::vector<FurnInstance>& instances = it->second;
                std::vector<FurnVertex> proto;
                furnPrototype((int)((it->first >> 24) & 0xff), (unsigned char)((it->first >> 16) & 0xff),
                              (unsigned char)((it->first >> 8) & 0xff), (unsigned char)(it->first & 0xff), proto);
                if (proto.empty()) continue;

                osg::BoundingBox protoBB;
                osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
                osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;
                osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
                va->reserve(proto.size()); na->reserve(proto.size()); ca->reserve(proto.size());
                for (size_t k = 0; k < proto.size(); ++k)
                {
                    va->push_back(proto[k].p); na->push_back(proto[k].n); ca->push_back(proto[k].c);
                    protoBB.expandBy(proto[k].p);
                }
                float radius = 1.0f;
                if (protoBB.valid())
                {
                    osg::Vec3 size(protoBB.xMax() - protoBB.xMin(),
                                   protoBB.yMax() - protoBB.yMin(),
                                   protoBB.zMax() - protoBB.zMin());
                    radius = size.length() * 0.5f;
                }
                osg::BoundingBox fullBB;
                osg::ref_ptr<osg::Vec3Array> ta = new osg::Vec3Array;
                osg::ref_ptr<osg::Vec4Array> ra = new osg::Vec4Array;
                osg::ref_ptr<osg::Vec3Array> sa = new osg::Vec3Array;
                ta->reserve(instances.size()); ra->reserve(instances.size()); sa->reserve(instances.size());
                for (size_t k = 0; k < instances.size(); ++k)
                {
                    const FurnInstance& ins = instances[k];
                    ta->push_back(ins.translation); ra->push_back(ins.rotation); sa->push_back(ins.scale);
                    osg::Vec3 r(radius, radius, radius);
                    fullBB.expandBy(ins.translation - r); fullBB.expandBy(ins.translation + r);
                }

                osg::Geometry* geom = newGeometry();
                geom->setVertexArray(va.get());
                geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
                geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
                geom->setVertexAttribArray((unsigned int)slots[0], ta.get(), osg::Array::BIND_PER_VERTEX);
                geom->setVertexAttribArray((unsigned int)slots[1], ra.get(), osg::Array::BIND_PER_VERTEX);
                geom->setVertexAttribArray((unsigned int)slots[2], sa.get(), osg::Array::BIND_PER_VERTEX);
                osg::DrawArrays* da = new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)proto.size());
                da->setNumInstances((GLsizei)instances.size()); da->dirty();
                geom->addPrimitiveSet(da);
                if (fullBB.valid()) geom->setInitialBound(fullBB);
                geom->setDrawCallback(s_callback.get());
                osg::StateSet* ss = geom->getOrCreateStateSet();
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
                ss->setDefine("VERSE_INSTANCING");
#endif
                ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
                result.push_back(geom);
            }
            size_t emitted = 0;
            for (size_t i = 0; i < result.size(); ++i)
            {
                const osg::DrawArrays* da =
                    dynamic_cast<const osg::DrawArrays*>(result[i]->getPrimitiveSet(0));
                if (da) emitted += (size_t)da->getNumInstances();
            }
            OSG_NOTICE << "[Ctl1] furniture instancing: origin=(" << ox << "," << oz
                       << ") groups=" << result.size() << " instances=" << emitted
                       << "/" << n << std::endl;
            return result;
        }

        // Baked fallback: keep the original merged path when instancing is
        // disabled (the default), preserving the existing visual behaviour.
        std::vector<FurnVertex> all;
        all.reserve(n * 48);
        for (size_t i = 0; i < n; ++i)
        {
            const unsigned char* p = rec + i * 20;
            int kind = p[0];
            float x = *(const float*)(p + 4), y = *(const float*)(p + 8), z = *(const float*)(p + 12);
            float rot = *(const float*)(p + 16);
            std::vector<FurnVertex> proto;
            furnPrototype(kind, p[1], p[2], p[3], proto);
            if (proto.empty()) continue;
            float cs = cosf(rot), sn = sinf(rot);
            size_t base = all.size();
            all.resize(base + proto.size());
            for (size_t k = 0; k < proto.size(); ++k)
            {
                const FurnVertex& s = proto[k];
                FurnVertex& d = all[base + k];
                d.p = osg::Vec3((float)ox + x + s.p.x()*cs - s.p.y()*sn,
                                -(float)oz - z + s.p.x()*sn + s.p.y()*cs, y + s.p.z());
                d.n = osg::Vec3(s.n.x()*cs - s.n.y()*sn, s.n.x()*sn + s.n.y()*cs, s.n.z());
                d.c = s.c;
            }
        }
        if (all.empty()) return result;
        osg::Geometry* geom = newGeometry();
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
        va->reserve(all.size()); na->reserve(all.size()); ca->reserve(all.size());
        for (size_t i = 0; i < all.size(); ++i)
        { va->push_back(all[i].p); na->push_back(all[i].n); ca->push_back(all[i].c); }
        geom->setVertexArray(va.get());
        geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)all.size()));
        result.push_back(geom);
        return result;
    }

    // ---- macro (far LoD) tiles --------------------------------------------------

    static const double MACRO_SIZE = 2048.0;  // metres, the client's manifest.macro

    // The far city: an unindexed triangle soup, pos Int16 x3 (metres = raw * scale,
    // then xz shrunk 0.996 and y dropped 0.6 exactly like the client's uScale pass
    // to avoid poking through / z-fighting with the near tiles) and col Uint8 x4
    // sRGB vertex colors. The client lights it two-sided (derivative normals flipped
    // towards the viewer), so culling is disabled here and normals follow winding.
    static osg::Geometry* makeFarCity(const Tile& tile)
    {
        size_t count = 0; const short* pos = tile.data<short>("pos", count);
        size_t cCount = 0; const unsigned char* col = tile.data<unsigned char>("col", cCount);
        if (!pos || count < 9 || !col || cCount < (count / 3) * 4) return NULL;
        size_t n = count / 3;  // vertices (3 per triangle, no index section)
        const double s = tile.scale * 0.996, ox = tile.origin[0], oz = tile.origin[1];

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(n);
        for (size_t i = 0; i < n; ++i)
            (*va)[i] = osg::Vec3((float)(ox + pos[i * 3] * s),
                                 (float)(-(oz + pos[i * 3 + 2] * s)),
                                 (float)(pos[i * 3 + 1] * tile.scale - 0.6));
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(n);
        for (size_t i = 0; i < n; ++i)
        {
            const unsigned char* c = col + i * 4;
            (*ca)[i] = osg::Vec4(srgbToLinear(c[0] / 255.0f), srgbToLinear(c[1] / 255.0f),
                                 srgbToLinear(c[2] / 255.0f), c[3] / 255.0f);
        }
        // Triangles sitting at sea level are the coarse skyline drawn over the
        // harbour; the water plane hides their base, so they would float on the
        // horizon as detached slabs. Drop them (the far carpet cull above uses
        // the same threshold).
        size_t kept = 0, editTris = 0;
        for (size_t i = 0; i + 2 < n; i += 3)
        {
            if ((*va)[i].z() < 1.2f && (*va)[i + 1].z() < 1.2f && (*va)[i + 2].z() < 1.2f) continue;
            // and the coarse ground a layer has opened up: at this scale a park
            // carpet triangle spans the whole terrace pit and lids it
            if (osgVerse::Ctl1GroundFilter::insideEdit(
                    ((*va)[i].x() + (*va)[i + 1].x() + (*va)[i + 2].x()) / 3.0f,
                    ((*va)[i].y() + (*va)[i + 1].y() + (*va)[i + 2].y()) / 3.0f))
            { ++editTris; continue; }
            if (kept != i)
            {
                (*va)[kept] = (*va)[i]; (*va)[kept + 1] = (*va)[i + 1]; (*va)[kept + 2] = (*va)[i + 2];
                (*ca)[kept] = (*ca)[i]; (*ca)[kept + 1] = (*ca)[i + 1]; (*ca)[kept + 2] = (*ca)[i + 2];
            }
            kept += 3;
        }
        if (kept < n)
        {
            OSG_INFO << "[Ctl1] far_city: dropped " << (n - kept) / 3 << " water-level triangles, "
                     << editTris << " edited" << std::endl;
            va->resize(kept); ca->resize(kept); n = kept;
            if (n < 3) return NULL;
        }
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(n);
        // flat per-face normals from the winding; same dangling-vertex guard as above
        for (size_t i = 0; i + 2 < n; i += 3)
        {
            osg::Vec3 e1 = (*va)[i + 1] - (*va)[i], e2 = (*va)[i + 2] - (*va)[i];
            osg::Vec3 nrm = e1 ^ e2;
            if (nrm.length() > 1e-8f) nrm.normalize(); else nrm.set(0.0f, 0.0f, 1.0f);
            (*na)[i] = nrm; (*na)[i + 1] = nrm; (*na)[i + 2] = nrm;
        }
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        geom->setVertexArray(va.get());
        geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)n));
        geom->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        return geom.release();
    }

    // The far ground: a (res+1)^2 Float32 relief grid over the 2048m macro extent
    // (the client draws it at terr - 0.5 with its matId-8 ground material)
    static osg::Geometry* makeFarTerrain(const Tile& tile)
    {
        size_t count = 0; const float* grid = tile.data<float>("terr", count);
        if (!grid) return NULL;
        int res = 32, n = res + 1;
        if ((int)count != n * n) return NULL;
        const double cell = MACRO_SIZE / (double)res;
        const double ox = tile.origin[0], oz = tile.origin[1];

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(n * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                (*va)[j * n + i] = osg::Vec3((float)(ox + i * cell), (float)(-(oz + j * cell)),
                                             (float)(grid[j * n + i] - 0.5));
        // The far ground covers the whole 2048m macro extent, including the
        // rivers and the bay. Without this cull its carpet lies 3.5m ABOVE the
        // sea plane, so every far tile paints grey concrete over the water out
        // to the horizon. Open-water cells (all four corners at sea level) are
        // dropped here and the water plane shows through instead.
        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        unsigned int seaCells = 0, openCells = 0;
        for (int j = 0; j < res; ++j)
            for (int i = 0; i < res; ++i)
            {
                unsigned int vi = i + j * n;
                // a cell a layer has opened up (a terrace pit) is left to the
                // near tile: at 64 m a far cell would lid it at park level
                if (osgVerse::Ctl1GroundFilter::insideEdit(
                        (float)(ox + (i + 0.5) * cell), (float)(-(oz + (j + 0.5) * cell))))
                { ++openCells; continue; }
                float h = osg::maximum(osg::maximum(grid[vi], grid[vi + n]),
                                       osg::maximum(grid[vi + 1], grid[vi + n + 1]));
                if (h < 1.0f) { ++seaCells; continue; }
                de->push_back(vi); de->push_back(vi + n); de->push_back(vi + 1);
                de->push_back(vi + n); de->push_back(vi + n + 1); de->push_back(vi + 1);
            }
        if (seaCells > 0 && openCells > 0)
            OSG_INFO << "[Ctl1] far_ground: skipped " << seaCells << " open-water cells, "
                     << openCells << " edited cells" << std::endl;
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        geom->setVertexArray(va.get()); geom->addPrimitiveSet(de.get());
        osg::Vec4 base = srgbToLinear(osg::Vec4(0.451f, 0.459f, 0.416f, 1.0f));  // #73756A far carpet
        osg::ref_ptr<osg::Vec2Array> ua = new osg::Vec2Array(n * n);
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(n * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
            {
                double wx = ox + i * cell, wy = -(oz + j * cell);
                size_t k = (size_t)j * n + i;
                (*ua)[k] = osg::Vec2((float)(wx / 2.0), (float)(wy / 2.0));
                // the far carpet shares the near asphalt's lot field, so a block
                // face keeps its pour tone across the near/far switch (GT13)
                double lt = lotScale(wx, wy, 80.0, 11u, 1.38);
                (*ca)[k] = osg::Vec4((float)(base.r() * lt), (float)(base.g() * lt),
                                     (float)(base.b() * lt), 1.0f);
            }
        geom->setTexCoordArray(0, ua.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        osg::StateSet* ss = geom->getOrCreateStateSet();
        ss->setTextureAttributeAndModes(0, getGroundTexture(1, false), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(3, getGroundTexture(1, true), osg::StateAttribute::ON);
        osgUtil::SmoothingVisitor::smooth(*geom);
        return geom.release();
    }

    // ---- Road graph (simulation foundation) ---------------------------------
    bool parseRoadRecords(const Tile& tile, std::vector<RoadRecord>& out)
    {
        size_t recBytes = 0;
        const unsigned char* p = tile.data<unsigned char>("roads", recBytes);
        if (!p || recBytes < 24) return false;
        size_t n = recBytes / 24;
        out.clear(); out.reserve(n);
        for (size_t i = 0; i < n; ++i)
        {
            const unsigned char* r = p + i*24;
            RoadRecord rec;
            rec.start = (unsigned int)r[0] | ((unsigned int)r[1] << 8) |
                        ((unsigned int)r[2] << 16) | ((unsigned int)r[3] << 24);
            rec.len = (unsigned int)r[4] | ((unsigned int)r[5] << 8);
            rec.rclass = r[6];
            rec.oneway = (signed char)r[7];
            memcpy(&rec.width, r+8, 4);
            rec.lanes = r[12]; rec.park = r[13]; rec.level = r[14]; rec.speed = r[15];
            rec.nameIdx = (unsigned int)r[16] | ((unsigned int)r[17] << 8);
            rec.mouthA = r[18] * 0.25f; rec.mouthB = r[19] * 0.25f;
            rec.segId = (unsigned int)r[20] | ((unsigned int)r[21] << 8) |
                        ((unsigned int)r[22] << 16) | ((unsigned int)r[23] << 24);
            out.push_back(rec);
        }
        return true;
    }

    // Canonical node key: client _canon() uses round(x)_round(z) with an
    // optional height suffix, so 1 m quantisation on X/Z and Y. Pack into
    // 64-bit as (x<<42)|(y<<21)|z with 1 m units and +/-2M range.
    long long roadNodeKey(float x, float y, float z)
    {
        long long ix = (long long)osg::round(x), iy = (long long)osg::round(y), iz = (long long)osg::round(z);
        // bring into non-negative 21-bit fields
        const long long OFF = 1048576LL;
        ix = osg::clampBetween(ix + OFF, 0LL, 2097151LL);
        iy = osg::clampBetween(iy + OFF, 0LL, 2097151LL);
        iz = osg::clampBetween(iz + OFF, 0LL, 2097151LL);
        return (ix << 42) | (iy << 21) | iz;
    }

    RoadGraph buildRoadGraph(const Tile& tile)
    {
        RoadGraph graph;
        std::vector<RoadRecord> recs;
        if (!parseRoadRecords(tile, recs)) return graph;
        size_t vertCount = 0;
        const float* verts = tile.data<float>("roadVerts", vertCount);
        if (!verts) return graph;

        // Decode each record into a world-space edge with cumulative distance.
        std::vector<RoadEdge> edges;
        for (size_t i = 0; i < recs.size(); ++i)
        {
            const RoadRecord& rec = recs[i];
            // Non-vehicular ("pedestrian street") records are kept when they
            // carry a name: the Broadway plaza in Times Square is compiled as
            // such a ribbon, and the static furniture layer needs its centre
            // line and width to pave and furnish it. Unnamed park paths stay
            // out of the simulation graph.
            if ((rec.noTraffic() && rec.nameIdx >= tile.names.size()) ||
                rec.roadClass() >= 5 || rec.len < 2) continue;
            if (rec.len > vertCount || (size_t)(rec.start + rec.len) > vertCount) continue;
            RoadEdge e;
            e.id = (unsigned int)i;
            e.pedestrian = rec.noTraffic();
            e.width = rec.width;
            e.lanes = rec.lanes > 0 ? rec.lanes : 1;
            e.oneway = rec.oneway;
            e.speed = osg::maximum(rec.speed * 0.44704f, 6.0f);  // mph -> m/s
            e.rclass = rec.roadClass();
            e.segId = rec.segId;
            e.mouthA = rec.mouthA; e.mouthB = rec.mouthB;
            e.park = rec.park; e.level = rec.level == 255 ? -1 : (int)rec.level;
            if (rec.nameIdx < tile.names.size()) e.name = tile.names[rec.nameIdx];

            float cum = 0.0f;
            for (unsigned int k = 0; k < rec.len; ++k)
            {
                const float* v = verts + (rec.start + k)*3;
                osg::Vec3 w(tile.origin[0] + v[0], -(tile.origin[1] + v[2]), v[1]);
                if (k > 0)
                {
                    const osg::Vec3& prev = e.pts.back();
                    float dx = w.x() - prev.x(), dy = w.y() - prev.y();
                    cum += sqrtf(dx*dx + dy*dy);
                }
                e.pts.push_back(w); e.cum.push_back(cum);
            }
            e.length = cum;
            if (e.length < 4.0f) continue;  // drop degenerate edges (client:963)
            edges.push_back(e);
        }

        // Canonical node clustering: 6m grid buckets, 12m snap radius, 3m height gate.
        struct NodeEntry { RoadNode node; osg::Vec3 pos; };
        std::vector<NodeEntry> entries;
        std::map<std::pair<int, int>, std::vector<unsigned int> > buckets;
        auto findOrCreateNode = [&](const osg::Vec3& pos) -> long long
        {
            int ci = (int)floorf(pos.x() / 6.0f), cj = (int)floorf(pos.y() / 6.0f);
            long long best = -1; float bestD = 12.0f;
            for (int di = -2; di <= 2; ++di)
                for (int dj = -2; dj <= 2; ++dj)
                {
                    std::map<std::pair<int,int>, std::vector<unsigned int> >::const_iterator itr =
                        buckets.find(std::make_pair(ci+di, cj+dj));
                    if (itr == buckets.end()) continue;
                    for (size_t q = 0; q < itr->second.size(); ++q)
                    {
                        const NodeEntry& ne = entries[itr->second[q]];
                        float dx = pos.x()-ne.pos.x(), dy = pos.y()-ne.pos.y();
                        float d = sqrtf(dx*dx + dy*dy);
                        if (d < bestD && fabsf(pos.z()-ne.pos.z()) <= 3.0f)
                            { bestD = d; best = ne.node.key; }
                    }
                }
            if (best >= 0) return best;
            NodeEntry ne;
            ne.node.key = roadNodeKey(pos.x(), pos.y(), pos.z());
            ne.node.pos = pos; ne.pos = pos;
            unsigned int idx = (unsigned int)entries.size();
            entries.push_back(ne);
            buckets[std::make_pair(ci, cj)].push_back(idx);
            return ne.node.key;
        };

        for (size_t i = 0; i < edges.size(); ++i)
        {
            RoadEdge& e = edges[i];
            e.nodeA = findOrCreateNode(e.pts.front());
            e.nodeB = findOrCreateNode(e.pts.back());
        }
        // Build nodes only. Out-lists are populated by Ctl1RoadGraphManager
        // after edge ids are remapped to global ids; filling them here with
        // tile-local edge ids duplicates every link during the merge.
        std::map<long long, unsigned int> keyToIdx;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            RoadNode n = entries[i].node;
            keyToIdx[n.key] = (unsigned int)graph.nodes.size();
            graph.nodes.push_back(n);
        }
        graph.edges = edges;

        // Signals from header nodes [x, z, signal].
        for (size_t i = 0; i < tile.nodes.size(); ++i)
        {
            const std::vector<double>& nd = tile.nodes[i];
            if (nd.size() < 3 || nd[2] == 0.0) continue;
            osg::Vec3 pos(tile.origin[0] + nd[0], -(tile.origin[1] + nd[1]), 0.0f);
            long long key = findOrCreateNode(pos);
            if (keyToIdx.count(key)) graph.nodes[keyToIdx[key]].signal = true;
            else
            {
                RoadNode n; n.key = key; n.pos = pos; n.signal = true;
                keyToIdx[key] = (unsigned int)graph.nodes.size();
                graph.nodes.push_back(n);
            }
        }
        return graph;
    }

    // Legacy approximate centre-line dashes, enabled only by
    // --synthetic-centrelines for A/B. The compiled ground soups already bake
    // crosswalks, stop bars, arrows, parking/bike lanes and the correct
    // one-way/two-way paint; this layer ignores those rules and can duplicate
    // or cross them, so it is not part of the default scene.
    osg::Geometry* makeRoads(const Tile& tile)
    {
        size_t recBytes = 0, vertCount = 0;
        const unsigned char* recs = tile.data<unsigned char>("roads", recBytes);
        const float* verts = tile.data<float>("roadVerts", vertCount);
        if (!recs || !verts || recBytes < 24 || vertCount == 0) return NULL;
        const size_t nRec = recBytes / 24;

        osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> n = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> c = new osg::Vec4Array;
        osg::Vec4 yellow = srgbToLinear(GROUND_STYLES[4].color);
        osg::Vec4 white = srgbToLinear(GROUND_STYLES[3].color);
        auto emitDash = [&](const osg::Vec3& a, const osg::Vec3& b,
                            const osg::Vec3& perp, float half, const osg::Vec4& col)
        {
            osg::Vec3 p0=a+perp*half, p1=a-perp*half, p2=b-perp*half, p3=b+perp*half;
            v->push_back(p0); v->push_back(p1); v->push_back(p2);
            v->push_back(p0); v->push_back(p2); v->push_back(p3);
            for (int q=0; q<6; ++q) { n->push_back(osg::Vec3(0,0,1)); c->push_back(col); }
        };
        for (size_t r = 0; r < nRec; ++r)
        {
            const unsigned char* p = recs + r*24;
            unsigned int start = (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
                                 ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
            unsigned int len = (unsigned int)p[4] | ((unsigned int)p[5] << 8);
            bool noTraffic = (p[6] & 0x80) != 0;
            if (noTraffic || len < 2) continue;
            unsigned char rclass = p[6] & 0x7f;
            osg::Vec4 col = (rclass <= 2) ? yellow : white;
            float half = 0.075f;  // 15 cm wide centre dash
            const float dashOn = 3.0f, dashOff = 4.0f, period = dashOn + dashOff;
            float travelled = 0.0f;
            for (unsigned int k = 0; k + 1 < len; ++k)
            {
                unsigned int i0 = start + k, i1 = start + k + 1;
                if (i1 >= vertCount) break;
                const float* a = verts + i0*3; const float* b = verts + i1*3;
                osg::Vec3 wa(tile.origin[0]+a[0], -(tile.origin[1]+a[2]), a[1]+0.06f);
                osg::Vec3 wb(tile.origin[0]+b[0], -(tile.origin[1]+b[2]), b[1]+0.06f);
                osg::Vec3 dir = wb-wa; float dl = dir.length();
                if (dl < 0.2f) continue;
                osg::Vec3 perp(-dir.y()/dl, dir.x()/dl, 0.0f);
                // walk this polyline edge in dash-length steps from `travelled`
                float t = 0.0f;
                while (t < dl)
                {
                    float phase = fmodf(travelled + t, period);
                    float segLen = osg::minimum(dl - t, period - phase);
                    if (phase < dashOn)
                    {
                        float run = osg::minimum(segLen, dashOn - phase);
                        if (run > 0.05f)
                            emitDash(wa + dir*(t/dl), wa + dir*((t+run)/dl), perp, half, col);
                    }
                    t += segLen;
                }
                travelled += dl;
            }
        }
        if (v->empty()) return NULL;
        osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
        geom->setVertexArray(v.get()); geom->setNormalArray(n.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(c.get(), osg::Array::BIND_PER_VERTEX);
        osg::ref_ptr<osg::Vec2Array> uv = new osg::Vec2Array;
        for (size_t q = 0; q < v->size(); ++q) uv->push_back(osg::Vec2(0.0f, 0.0f));
        geom->setTexCoordArray(0, uv.get());
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, v->size()));
        return geom.release();
    }

    // Cheap high-impact ground detail: tree pits from the furn pool. The
    // dataset's own baked zebra crossings are left untouched; an old procedural
    // crossing layer is available behind --synthetic-crosswalks for A/B only.
    static osg::Geometry* makeGroundProps(const Tile& tile)
    {
        struct PropVertex { osg::Vec3 p, n; osg::Vec4 c; };
        std::vector<PropVertex> all;
        int treePits = 0, crossings = 0;
        const double ox = tile.origin[0], oz = tile.origin[1];
        auto worldPoint = [ox, oz](float lx, float lz, float ly)
        { return osg::Vec3((float)(ox + lx), (float)(-(oz + lz)), ly); };
        auto emitVertex = [&all](const osg::Vec3& p, const osg::Vec4& c)
        {
            PropVertex vv; vv.p = p; vv.n.set(0.0f, 0.0f, 1.0f); vv.c = c;
            all.push_back(vv);
        };
        auto emitQuad = [&emitVertex](const osg::Vec3& center, const osg::Vec3& dir,
                                      const osg::Vec3& perp, float halfL, float halfW,
                                      const osg::Vec4& c)
        {
            osg::Vec3 p0 = center - dir*halfL - perp*halfW;
            osg::Vec3 p1 = center + dir*halfL - perp*halfW;
            osg::Vec3 p2 = center + dir*halfL + perp*halfW;
            osg::Vec3 p3 = center - dir*halfL + perp*halfW;
            emitVertex(p0, c); emitVertex(p1, c); emitVertex(p2, c);
            emitVertex(p0, c); emitVertex(p2, c); emitVertex(p3, c);
        };

        size_t furnCount = 0;
        const unsigned char* furn = tile.data<unsigned char>("furn", furnCount);
        if (furn && furnCount >= 20)
        {
            osg::Vec4 shadow = srgbToLinear(osg::Vec4(0.10f, 0.09f, 0.07f, 1.0f));
            osg::Vec4 rim = srgbToLinear(osg::Vec4(0.45f, 0.43f, 0.39f, 1.0f));
            osg::Vec4 soil = srgbToLinear(osg::Vec4(0.21f, 0.16f, 0.11f, 1.0f));
            osg::Vec3 ax(1.0f, 0.0f, 0.0f), ay(0.0f, 1.0f, 0.0f);
            for (size_t i = 0; i + 20 <= furnCount; i += 20)
            {
                const unsigned char* p = furn + i;
                if (p[0] != 1) continue;  // TREE
                float lx = *(const float*)(p + 4), ly = *(const float*)(p + 8);
                float lz = *(const float*)(p + 12);
                float s = 0.86f + (p[1] % 5) * 0.06f;
                osg::Vec3 c = worldPoint(lx, lz, ly);
                emitQuad(c + osg::Vec3(0.0f, 0.0f, 0.045f), ax, ay, s*1.20f, s*1.20f, shadow);
                emitQuad(c + osg::Vec3(0.0f, 0.0f, 0.060f), ax, ay, s, s, rim);
                emitQuad(c + osg::Vec3(0.0f, 0.0f, 0.075f), ax, ay, s*0.84f, s*0.84f, soil);
                ++treePits;
            }
        }

        // The compiled dataset already paints zebra crossings into the ground
        // soup. Procedural copies stacked several sets on top of the baked
        // markings and read as a white grid at intersections. Keep the old
        // layer as an explicit A/B opt-in for regression comparisons only.
        if (osgVerse::Ctl1ShaderManager::instance()->isSyntheticCrosswalksEnabled())
        {
            size_t recBytes = 0, vertCount = 0;
            const unsigned char* recs = tile.data<unsigned char>("roads", recBytes);
            const float* verts = tile.data<float>("roadVerts", vertCount);
            osg::Vec4 white = srgbToLinear(GROUND_STYLES[3].color);
            if (recs && verts && recBytes >= 24 && vertCount)
            {
                const size_t nRec = recBytes / 24;
                for (size_t ni = 0; ni < tile.nodes.size(); ++ni)
                {
                    const std::vector<double>& nd = tile.nodes[ni];
                    if (nd.size() < 3 || nd[2] == 0.0) continue;
                    osg::Vec3 node = worldPoint((float)nd[0], (float)nd[1], 0.0f);
                    std::set<int> used;
                    for (size_t r = 0; r < nRec; ++r)
                    {
                        const unsigned char* p = recs + r*24;
                        if (p[6] & 0x80) continue;
                        unsigned int start = readU32LE(p), len = (unsigned int)p[4] | ((unsigned int)p[5] << 8);
                        if (len < 2 || (size_t)(start + len) > vertCount) continue;
                        osg::Vec3 pStart = worldPoint(verts[start*3], verts[start*3+2], verts[start*3+1]);
                        unsigned int endIdx = start + len - 1;
                        osg::Vec3 pEnd = worldPoint(verts[endIdx*3], verts[endIdx*3+2], verts[endIdx*3+1]);
                        auto near = [&node](const osg::Vec3& q)
                        { float dx = q.x() - node.x(), dy = q.y() - node.y(); return dx*dx + dy*dy < 196.0f; };
                        bool atStart = near(pStart), atEnd = !atStart && near(pEnd);
                        if (!atStart && !atEnd) continue;
                        unsigned int other = atStart ? start + 1 : endIdx - 1;
                        if (other >= vertCount) continue;
                        osg::Vec3 a = atStart ? pStart : pEnd;
                        osg::Vec3 b = worldPoint(verts[other*3], verts[other*3+2], verts[other*3+1]);
                        osg::Vec3 dir = b - a; dir.z() = 0.0f;
                        if (dir.length() < 0.5f) continue;
                        dir.normalize();
                        int angleKey = (int)floorf(atan2f(dir.y(), dir.x()) * 3.819719f + 0.5f);
                        if (!used.insert(angleKey).second) continue;

                        float width = 0.0f;
                        memcpy(&width, p + 8, 4);
                        if (width <= 0.0f || width > 30.0f) width = 8.0f;
                        width = osg::clampBetween(width, 6.0f, 22.0f);
                        osg::Vec3 perp(-dir.y(), dir.x(), 0.0f);
                        float edge = width*0.5f + 1.2f;
                        osg::Vec3 stop = node + dir*edge; stop.z() = a.z() + 0.070f;
                        emitQuad(stop, dir, perp, 0.18f, width*0.50f, white);
                        for (int k = 0; k < 5; ++k)
                        {
                            osg::Vec3 c = node + dir*(edge + 1.4f + k*0.85f);
                            c.z() = a.z() + 0.080f;
                            emitQuad(c, dir, perp, 0.24f, width*0.48f, white);
                        }
                        ++crossings;
                    }
                }
            }
        }

        if (all.empty()) return NULL;
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array;
        va->reserve(all.size()); na->reserve(all.size()); ca->reserve(all.size());
        for (size_t i = 0; i < all.size(); ++i)
        {
            va->push_back(all[i].p); na->push_back(all[i].n); ca->push_back(all[i].c);
        }
        geom->setVertexArray(va.get());
        geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)all.size()));
        geom->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
        OSG_NOTICE << "[Ctl1] ground props: tree pits=" << treePits
                   << " crosswalks=" << crossings << std::endl;
        return geom.release();
    }

    // The compiler draws a plaza's pedestrian streets (Times Square's Broadway
    // between 42nd and 47th) with the lane paint of the carriageway they
    // replaced; the client drops that paint while it builds its own ground
    // (tsqPlaza.js tpApply). The tiles still carry it, so it is dropped here:
    // a paint triangle whose centroid falls inside a non-vehicular road record
    // is not built. Crosswalks of the streets that cross the plaza are kept,
    // because those records are vehicular.
    struct PedestrianPiece { osg::Vec2 a, b; float hw; };

    static void buildPedestrianPieces(const Tile& tile, std::vector<PedestrianPiece>& out)
    {
        std::vector<RoadRecord> recs;
        if (!parseRoadRecords(tile, recs)) return;
        size_t vertCount = 0;
        const float* verts = tile.data<float>("roadVerts", vertCount);
        if (!verts || vertCount == 0) return;
        for (size_t i = 0; i < recs.size(); ++i)
        {
            const RoadRecord& rec = recs[i];
            if (!rec.noTraffic() || rec.len < 2) continue;
            if ((size_t)(rec.start + rec.len) > vertCount) continue;
            for (unsigned int k = 0; k + 1 < rec.len; ++k)
            {
                const float* p0 = verts + (rec.start + k) * 3;
                const float* p1 = verts + (rec.start + k + 1) * 3;
                PedestrianPiece piece;
                piece.a.set((float)(tile.origin[0] + p0[0]), (float)(-(tile.origin[1] + p0[2])));
                piece.b.set((float)(tile.origin[0] + p1[0]), (float)(-(tile.origin[1] + p1[2])));
                piece.hw = rec.width * 0.5f + 0.5f;
                out.push_back(piece);
            }
        }
    }

    static bool insidePedestrianStreet(const std::vector<PedestrianPiece>& pieces, const osg::Vec2& p)
    {
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            const PedestrianPiece& s = pieces[i];
            osg::Vec2 ab = s.b - s.a; float l2 = ab.length2();
            float t = (l2 > 1e-6f) ? osg::clampBetween(((p - s.a) * ab) / l2, 0.0f, 1.0f) : 0.0f;
            if ((p - (s.a + ab * t)).length() < s.hw) return true;
        }
        return false;
    }

    osg::Geode* buildGeode(const Tile& tile)
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        std::stringstream sstream;
        if (tile.isMacro)
            sstream << "valdrada_macro_tile_" << tile.mx << "_" << tile.mz;
        else
            sstream << "valdrada_ctl1_tile_" << tile.tx << "_" << tile.tz;
        geode->setName(sstream.str());
        if (tile.isMacro)
        {
            osg::Geometry* city = makeFarCity(tile);
            if (city)
            {
                city->setName("far_city");
                osgVerse::applyCtl1FarMaskShader(city->getOrCreateStateSet());
                geode->addDrawable(city);
            }
            osg::Geometry* ground = makeFarTerrain(tile);
            if (ground)
            {
                ground->setName("far_ground");
                osgVerse::applyCtl1FarMaskShader(ground->getOrCreateStateSet());
                geode->addDrawable(ground);
            }
            return geode.release();
        }

        osgVerse::Ctl1ShaderManager* manager = osgVerse::Ctl1ShaderManager::instance();
        GroundAOField aoField;
        if (manager->isGroundAOEnabled()) buildGroundAOField(tile, aoField);
        const GroundAOField* ao = aoField.empty() ? NULL : &aoField;
        PuddleField puddleField;
        if (manager->isPuddlesEnabled()) puddleField.init(tile);
        const PuddleField* puddles = puddleField.empty() ? NULL : &puddleField;

        osg::Geometry* terr = makeTerrain(tile, ao, puddles);
        if (terr)
        {
            terr->setName("terrain");
            osgVerse::applyCtl1GroundShader(terr->getOrCreateStateSet(), "terrain");
            geode->addDrawable(terr);
        }

        std::vector<PedestrianPiece> pedestrianStreets;
        for (size_t i = 0; i < sizeof(GROUND_STYLES) / sizeof(GroundStyle); ++i)
        {
            const GroundStyle& st = GROUND_STYLES[i];
            size_t count = 0; const float* v = tile.data<float>(st.name, count);
            if (!v) continue;
            // a pedestrian street keeps no lane paint (the client drops it too)
            std::vector<float> filtered;
            if (strncmp(st.name, "paint", 5) == 0)
            {
                if (pedestrianStreets.empty()) buildPedestrianPieces(tile, pedestrianStreets);
                if (!pedestrianStreets.empty())
                {
                    filtered.reserve(count);
                    for (size_t k = 0; k + 8 < count; k += 9)
                    {
                        osg::Vec2 c((float)(tile.origin[0] + (v[k] + v[k + 3] + v[k + 6]) / 3.0f),
                                    (float)(-(tile.origin[1] + (v[k + 2] + v[k + 5] + v[k + 8]) / 3.0f)));
                        if (insidePedestrianStreet(pedestrianStreets, c)) continue;
                        filtered.insert(filtered.end(), v + k, v + k + 9);
                    }
                    v = filtered.empty() ? NULL : &filtered[0];
                    count = filtered.size();
                    if (!v) continue;
                }
            }
            // cuts (a footprint taken out of the ground) and levels (a deck
            // raised or a pit sunk) a layer asked for
            std::vector<float> graded;
            if (osgVerse::Ctl1GroundFilter::applySection(st.name, v, count, tile.origin[0],
                                                         tile.origin[1], graded))
            {
                v = graded.empty() ? NULL : &graded[0];
                count = graded.size();
                if (!v) continue;
            }
            float reliefAmp = 0.0f;
            bool relief = manager->isGroundReliefEnabled() && microReliefStyle(st.name, reliefAmp);
            osg::Geometry* geom = relief
                ? makeReliefTriSoup(v, count, st.color, tile.origin[0], tile.origin[1],
                                    st.texKind, st.repeat, st.lotAmp, ao, puddles,
                                    901u + (unsigned int)i * 37u, reliefAmp)
                : makeTriSoup(v, count, st.color, tile.origin[0], tile.origin[1],
                              st.texKind, st.repeat, st.lotAmp, ao, puddles);
            if (geom)
            {
                geom->setName(st.name);
                osgVerse::applyCtl1GroundShader(geom->getOrCreateStateSet(), st.name);
                geode->addDrawable(geom);
            }
        }

        osg::Geometry* bldgs = makeBuildings(tile);
        if (bldgs)
        {
            bldgs->setName("buildings");
            osgVerse::applyCtl1BuildingShader(bldgs->getOrCreateStateSet());
            geode->addDrawable(bldgs);
        }

        std::vector<osg::Geometry*> furniture = makeFurniture(tile);
        for (size_t i = 0; i < furniture.size(); ++i)
        {
            furniture[i]->setName("furniture");
            geode->addDrawable(furniture[i]);
        }

        if (manager->isRoadsEnabled())
        {
            osg::Geometry* roads = makeRoads(tile);
            if (roads) { roads->setName("roads_centreline"); geode->addDrawable(roads); }
        }

        if (manager->isGroundPropsEnabled())
        {
            osg::Geometry* props = makeGroundProps(tile);
            if (props) { props->setName("ground_props"); geode->addDrawable(props); }
        }

        // Register the per-tile road graph with the global simulation network.
        // Canonical node keys let edges from neighbouring tiles join up.
        {
            RoadGraph g = buildRoadGraph(tile);
            unsigned int tileId = (unsigned int)(tile.tx * 10000 + tile.tz);
            osgVerse::Ctl1RoadGraphManager::instance()->addSegment(tileId, g.edges, g.nodes);
        }

        return geode.release();
    }

    osg::Geometry* buildTerrainGeometry(const Tile& tile)
    { return tile.isMacro ? makeFarTerrain(tile) : makeTerrain(tile); }
}
