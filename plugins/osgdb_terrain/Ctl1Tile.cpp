#include <osg/io_utils>
#include <osg/Version>
#include <osg/Math>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/Texture2D>
#include <osgUtil/SmoothingVisitor>
#include <readerwriter/Ctl1Shader.h>
#include "Ctl1Tile.h"
#include <cfloat>
#include <cstring>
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
            case 't': v.type = JsonValue::BOOL; v.b = true; p += 4; return true;
            case 'f': v.type = JsonValue::BOOL; v.b = false; p += 5; return true;
            case 'n': v.type = JsonValue::NIL; p += 4; return true;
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


    // Carved terrain heightfield: (res+1)^2 grid over the 512m tile
    // TL26 lowering helper (defined after GROUND_STYLES below)
    static void lowerTerrainUnderSections(const Tile& tile, const float* grid,
                                          std::vector<float>& terrDraw, int res);

    static osg::Geometry* makeTerrain(const Tile& tile)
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
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
            {
                double wx = ox + i * cell, wy = -(oz + j * cell);
                size_t k = (size_t)j * n + i;
                (*ua)[k] = osg::Vec2((float)(wx / 2.0), (float)(wy / 2.0));
                double lt = lotScale(wx, wy, 80.0, 17u, 1.12);   // mild lot on the soil
                (*ca)[k] = osg::Vec4((float)(base.r() * lt), (float)(base.g() * lt),
                                     (float)(base.b() * lt), 1.0f);
            }
        geom->setTexCoordArray(0, ua.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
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
                                      float repeat = 2.0f, double lotAmp = 1.0)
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

        // Planar world-space UVs: one texture address space for the whole city,
        // so the grain never repeats with the tile grid
        if (texKind > 0)
        {
            osg::ref_ptr<osg::Vec2Array> ua = new osg::Vec2Array(n);
            for (size_t i = 0; i < n; ++i)
                (*ua)[i] = osg::Vec2((float)((ox + v[i * 3]) / repeat), (float)(-(oz + v[i * 3 + 2]) / repeat));
            geom->setTexCoordArray(0, ua.get(), osg::Array::BIND_PER_VERTEX);
        }

        osg::Vec4 base = srgbToLinear(color);
        if (lotAmp > 1.0001)
        {
            // GT13 lot: flat per triangle (sampled at its centroid), so a block
            // face keeps one pour tone and the joints stay crisp
            osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(n);
            for (size_t i = 0; i + 2 < n; i += 3)
            {
                double cx = ((ox + v[i * 3]) + (ox + v[i * 3 + 3]) + (ox + v[i * 3 + 6])) / 3.0;
                double cy = (-(oz + v[i * 3 + 2]) + -(oz + v[i * 3 + 5]) + -(oz + v[i * 3 + 8])) / 3.0;
                double k = lotScale(cx, cy, 80.0, 11u, lotAmp);
                osg::Vec4 c((float)(base.r() * k), (float)(base.g() * k), (float)(base.b() * k), base.a());
                (*ca)[i] = c; (*ca)[i + 1] = c; (*ca)[i + 2] = c;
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
        const osg::Vec4 bark = srgbToLinear(osg::Vec4(0.34f, 0.28f, 0.20f, 1.0f));
        const osg::Vec4 leaf = srgbToLinear(osg::Vec4(0.24f + (p0 % 5) * 0.015f,
                                                     0.35f + (p0 % 3) * 0.015f, 0.16f, 1.0f));
        const osg::Vec4 metal = srgbToLinear(osg::Vec4(0.45f, 0.47f, 0.48f, 1.0f));
        const osg::Vec4 dark = srgbToLinear(osg::Vec4(0.16f, 0.17f, 0.17f, 1.0f));
        const osg::Vec4 red = srgbToLinear(osg::Vec4(0.62f, 0.13f, 0.10f, 1.0f));
        const osg::Vec4 yellow = srgbToLinear(osg::Vec4(0.78f, 0.63f, 0.16f, 1.0f));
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
        case 5: case 6: // SIGNAL_MAST / PED: mast + signal head
            furnCyl(p, 0, 0, 0, 0.09f, 6.0f, dark, 7);
            furnBox(p, 0.5f, 0, 5.6f, 1.0f, 0.10f, 0.10f, dark);
            furnBox(p, 1.0f, 0, 4.7f, 0.36f, 0.30f, 1.0f, dark);
            furnCyl(p, 1.0f, 0.16f, 5.1f, 0.08f, 0.02f, red, 6);
            furnCyl(p, 1.0f, 0.16f, 4.7f, 0.08f, 0.02f, yellow, 6);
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

    static osg::Geometry* makeFurniture(const Tile& tile)
    {
        size_t count = 0; const unsigned char* rec = tile.data<unsigned char>("furn", count);
        if (!rec || count < 20) return NULL;
        const size_t n = count / 20;
        const double ox = tile.origin[0], oz = tile.origin[1];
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
                                -(float)oz - z + s.p.x()*sn + s.p.y()*cs, s.p.z());
                d.n = osg::Vec3(s.n.x()*cs - s.n.y()*sn, s.n.x()*sn + s.n.y()*cs, s.n.z());
                d.c = s.c;
            }
        }
        if (all.empty()) return NULL;
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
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
        return geom.release();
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
        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        for (int j = 0; j < res; ++j)
            for (int i = 0; i < res; ++i)
            {
                unsigned int vi = i + j * n;
                de->push_back(vi); de->push_back(vi + n); de->push_back(vi + 1);
                de->push_back(vi + n); de->push_back(vi + n + 1); de->push_back(vi + 1);
            }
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
            if (city) { city->setName("far_city"); geode->addDrawable(city); }
            osg::Geometry* ground = makeFarTerrain(tile);
            if (ground) { ground->setName("far_ground"); geode->addDrawable(ground); }
            return geode.release();
        }

        osg::Geometry* terr = makeTerrain(tile);
        if (terr) geode->addDrawable(terr);

        for (size_t i = 0; i < sizeof(GROUND_STYLES) / sizeof(GroundStyle); ++i)
        {
            const GroundStyle& st = GROUND_STYLES[i];
            size_t count = 0; const float* v = tile.data<float>(st.name, count);
            if (!v) continue;
            osg::Geometry* geom = makeTriSoup(v, count, st.color, tile.origin[0], tile.origin[1],
                                              st.texKind, st.repeat, st.lotAmp);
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

        osg::Geometry* furn = makeFurniture(tile);
        if (furn) { furn->setName("furniture"); geode->addDrawable(furn); }
        return geode.release();
    }

    osg::Geometry* buildTerrainGeometry(const Tile& tile)
    { return tile.isMacro ? makeFarTerrain(tile) : makeTerrain(tile); }
}
