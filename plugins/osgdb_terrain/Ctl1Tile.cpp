#include <osg/io_utils>
#include <osg/Version>
#include <osg/Math>
#include <osg/Geometry>
#include <osg/Geode>
#include <osgUtil/SmoothingVisitor>
#include "Ctl1Tile.h"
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

    template<typename T> const T* Tile::data(const std::string& name, size_t& count) const
    {
        std::map<std::string, Section>::const_iterator itr = sections.find(name);
        if (itr == sections.end() || itr->second.bytes == 0) { count = 0; return NULL; }
        count = itr->second.length;
        return reinterpret_cast<const T*>(&(buffer[0]) + headerBase + itr->second.offset);
    }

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
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(1);
        (*ca)[0] = srgbToLinear(osg::Vec4(0.431f, 0.447f, 0.376f, 1.0f));  // #6E7260 urban soil
        geom->setColorArray(ca.get(), osg::Array::BIND_OVERALL);
        osgUtil::SmoothingVisitor::smooth(*geom);
        return geom.release();
    }

    // Ground material sections: unindexed triangle soups of (x, y, z) floats,
    // x/z tile-local, y absolute elevation. One geometry per section.
    //
    // Colors are sRGB references (converted to linear at use): textured ones use
    // the mean of the client's own <name>_col.jpg texture; painted/rail families
    // are eyeballed against Street View. Stored as linear-1 sRGB floats.
    struct GroundStyle { const char* name; osg::Vec4 color; };
    static const GroundStyle GROUND_STYLES[] =
    {
        { "asphalt",  osg::Vec4(0.169f, 0.169f, 0.157f, 1.0f) },  // #2B2B28 asphalt_col mean
        { "sidewalk", osg::Vec4(0.294f, 0.250f, 0.211f, 1.0f) },  // #4B4036 paving_col mean
        { "curb",     osg::Vec4(0.470f, 0.450f, 0.409f, 1.0f) },  // #787368 concrete_col mean
        { "paintW",   osg::Vec4(0.847f, 0.839f, 0.816f, 1.0f) },  // #D8D6D0 aged thermoplastic
        { "paintY",   osg::Vec4(0.824f, 0.643f, 0.133f, 1.0f) },  // #D2A422
        { "paintG",   osg::Vec4(0.243f, 0.557f, 0.306f, 1.0f) },  // #3E8E4E
        { "grass",    osg::Vec4(0.353f, 0.478f, 0.227f, 1.0f) },  // #5A7A3A lawn
        { "grassU",   osg::Vec4(0.384f, 0.502f, 0.290f, 1.0f) },  // #62804A campus lawn
        { "path",     osg::Vec4(0.541f, 0.478f, 0.361f, 1.0f) },  // #8A7A5C soil trail
        { "brick",    osg::Vec4(0.710f, 0.573f, 0.455f, 1.0f) },  // #B59274 brick_col mean
        { "gutter",   osg::Vec4(0.137f, 0.137f, 0.122f, 1.0f) },  // #23231F tar seam
        { "busred",   osg::Vec4(0.659f, 0.196f, 0.149f, 1.0f) },  // #A83226 bus lane
        { "warn",     osg::Vec4(0.784f, 0.604f, 0.157f, 1.0f) },  // #C89A28
        { "warnIron", osg::Vec4(0.431f, 0.439f, 0.463f, 1.0f) },  // #6E7076
        { "plaza",    osg::Vec4(0.337f, 0.340f, 0.330f, 1.0f) },  // #565754 cpave_col mean
        { "gravel",   osg::Vec4(0.643f, 0.578f, 0.439f, 1.0f) },  // #A49370 cgranite_col mean
        { "apron",    osg::Vec4(0.431f, 0.459f, 0.439f, 1.0f) },  // #6E7570 shore apron
        { "rsteel",   osg::Vec4(0.557f, 0.565f, 0.580f, 1.0f) },  // #8E9094 rail steel
        { "rbal",     osg::Vec4(0.502f, 0.494f, 0.463f, 1.0f) },  // #807E76 ballast
        { "rtop",     osg::Vec4(0.420f, 0.408f, 0.369f, 1.0f) },  // #6B685E sleeper bed
        { "rtopA",    osg::Vec4(0.651f, 0.620f, 0.557f, 1.0f) },  // #A69E8E bearing section
        { "rwall",    osg::Vec4(0.549f, 0.541f, 0.510f, 1.0f) },  // #8C8A82 cut wall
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

    static osg::Geometry* makeTriSoup(const float* v, size_t count, const osg::Vec4& color, double ox, double oz)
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
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(1);
        (*ca)[0] = srgbToLinear(color);
        geom->setColorArray(ca.get(), osg::Array::BIND_OVERALL);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)n));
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

        std::vector<osg::Vec3> verts; std::vector<osg::Vec3> norms; std::vector<osg::Vec4> cols;
        verts.reserve(256); norms.reserve(256); cols.reserve(256);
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
                for (int q = 0; q < 6; ++q) { verts.push_back(v[q]); norms.push_back(nrm); cols.push_back(col); }
            }

            // top face (roof), slightly darker
            std::vector<unsigned int> tris = triangulateRing(ring);
            osg::Vec4 roof(r * 0.5f, g * 0.5f, bb * 0.5f, 1.0f);
            for (size_t k = 0; k + 2 < tris.size(); k += 3)
            {
                const osg::Vec2& a = ring[tris[k]], &bq = ring[tris[k + 1]], &c = ring[tris[k + 2]];
                osg::Vec3 va(a.x(), a.y(), topY), vb(bq.x(), bq.y(), topY), vc(c.x(), c.y(), topY);
                osg::Vec3 nrm(0.0f, 0.0f, 1.0f);
                osg::Vec3 v[3] = { va, vb, vc };
                for (int q = 0; q < 3; ++q) { verts.push_back(v[q]); norms.push_back(nrm); cols.push_back(roof); }
            }
            // base face omitted (invisible from above); courtyard holes (bholes) TODO
        }

        if (verts.empty()) return NULL;
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(verts.begin(), verts.end());
        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(norms.begin(), norms.end());
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(cols.begin(), cols.end());
        geom->setVertexArray(va.get());
        geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
        geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)verts.size()));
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
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(1);
        (*ca)[0] = srgbToLinear(osg::Vec4(0.451f, 0.459f, 0.416f, 1.0f));  // #73756A far carpet
        geom->setColorArray(ca.get(), osg::Array::BIND_OVERALL);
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
            size_t count = 0; const float* v = tile.data<float>(GROUND_STYLES[i].name, count);
            if (!v) continue;
            osg::Geometry* geom = makeTriSoup(v, count, GROUND_STYLES[i].color, tile.origin[0], tile.origin[1]);
            if (geom) { geom->setName(GROUND_STYLES[i].name); geode->addDrawable(geom); }
        }

        osg::Geometry* bldgs = makeBuildings(tile);
        if (bldgs) { bldgs->setName("buildings"); geode->addDrawable(bldgs); }
        return geode.release();
    }

    osg::Geometry* buildTerrainGeometry(const Tile& tile)
    { return tile.isMacro ? makeFarTerrain(tile) : makeTerrain(tile); }
}
