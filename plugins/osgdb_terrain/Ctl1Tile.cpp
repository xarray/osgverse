#include <osg/io_utils>
#include <osg/Version>
#include <osg/Math>
#include <osg/Geometry>
#include <osg/Geode>
#include <osgUtil/SmoothingVisitor>
#include "Ctl1Tile.h"
#include <cstring>
#include <sstream>

namespace osgVerseCtl1
{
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
        std::streamoff size = (in.good()) ? in.tellg() : -1;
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
    static osg::Geometry* makeTerrain(const Tile& tile)
    {
        size_t count = 0; const float* grid = tile.data<float>("terrain", count);
        if (!grid) return NULL;
        int res = tile.res, n = res + 1;
        if ((int)count != n * n) return NULL;
        const double cell = 512.0 / (double)res;
        const double ox = tile.origin[0], oz = tile.origin[1];

        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(n * n);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                (*va)[j * n + i] = osg::Vec3((float)(ox + i * cell), (float)(-(oz + j * cell)), grid[j * n + i]);

        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        for (int j = 0; j < res; ++j)
            for (int i = 0; i < res; ++i)
            {
                unsigned int vi = i + j * n;
                de->push_back(vi); de->push_back(vi + 1); de->push_back(vi + n);
                de->push_back(vi + n); de->push_back(vi + 1); de->push_back(vi + n + 1);
            }
        osg::ref_ptr<osg::Geometry> geom = newGeometry();
        geom->setVertexArray(va.get()); geom->addPrimitiveSet(de.get());
        osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(1);
        (*ca)[0] = osg::Vec4(0.44f, 0.47f, 0.44f, 1.0f);
        geom->setColorArray(ca.get(), osg::Array::BIND_OVERALL);
        osgUtil::SmoothingVisitor::smooth(*geom);
        return geom.release();
    }

    // Ground material sections: unindexed triangle soups of (x, y, z) floats,
    // x/z tile-local, y absolute elevation. One geometry per section.
    struct GroundStyle { const char* name; osg::Vec4 color; };
    static const GroundStyle GROUND_STYLES[] =
    {
        // Approximate palette of the client's ground shader (assemble.js); adjust later
        { "asphalt",  osg::Vec4(0.24f, 0.24f, 0.26f, 1.0f) },
        { "sidewalk", osg::Vec4(0.55f, 0.55f, 0.55f, 1.0f) },
        { "curb",     osg::Vec4(0.75f, 0.75f, 0.75f, 1.0f) },
        { "paintW",   osg::Vec4(0.92f, 0.92f, 0.90f, 1.0f) },
        { "paintY",   osg::Vec4(0.85f, 0.70f, 0.15f, 1.0f) },
        { "paintG",   osg::Vec4(0.70f, 0.85f, 0.70f, 1.0f) },
        { "grass",    osg::Vec4(0.35f, 0.55f, 0.30f, 1.0f) },
        { "grassU",   osg::Vec4(0.40f, 0.60f, 0.32f, 1.0f) },
        { "path",     osg::Vec4(0.65f, 0.55f, 0.45f, 1.0f) },
        { "brick",    osg::Vec4(0.55f, 0.30f, 0.25f, 1.0f) },
        { "gutter",   osg::Vec4(0.45f, 0.45f, 0.48f, 1.0f) },
        { "busred",   osg::Vec4(0.75f, 0.25f, 0.20f, 1.0f) },
        { "warn",     osg::Vec4(0.85f, 0.60f, 0.15f, 1.0f) },
        { "warnIron", osg::Vec4(0.45f, 0.45f, 0.50f, 1.0f) },
        { "apron",    osg::Vec4(0.45f, 0.50f, 0.48f, 1.0f) },
        { "rsteel",   osg::Vec4(0.55f, 0.57f, 0.60f, 1.0f) },
        { "rbal",     osg::Vec4(0.50f, 0.52f, 0.55f, 1.0f) },
        { "rtop",     osg::Vec4(0.60f, 0.62f, 0.65f, 1.0f) },
        { "rtopA",    osg::Vec4(0.65f, 0.67f, 0.70f, 1.0f) },
        { "rwall",    osg::Vec4(0.50f, 0.52f, 0.55f, 1.0f) },
    };

    static osg::Geometry* makeTriSoup(const float* v, size_t count, const osg::Vec4& color, double ox, double oz)
    {
        size_t n = count / 3;
        if (n < 3) return NULL;
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(n);
        for (size_t i = 0; i < n; ++i)
            (*va)[i] = osg::Vec3((float)(ox + v[i * 3]), (float)(-(oz + v[i * 3 + 2])), v[i * 3 + 1]);

        osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(n);
        for (size_t i = 0; i < n; i += 3)  // per-face normals of the triangle soup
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
        (*ca)[0] = color;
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
            float r = rec[18] / 255.0f, g = rec[19] / 255.0f, bb = rec[20] / 255.0f;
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

    osg::Geode* buildGeode(const Tile& tile)
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        std::stringstream sstream;
        sstream << "valdrada_ctl1_tile_" << tile.tx << "_" << tile.tz;
        geode->setName(sstream.str());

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

    osg::Geometry* buildTerrainGeometry(const Tile& tile) { return makeTerrain(tile); }
}
