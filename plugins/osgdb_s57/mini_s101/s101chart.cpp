// ============================================================================
// osgS57::S101 -- native S-101 reader implementation
// ============================================================================
#include "s101chart.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace osgS101 {

namespace {

const unsigned char kUT = 0x1F;
const unsigned char kFT = 0x1E;

unsigned int u8at(const unsigned char* p, std::size_t n, std::size_t o)
{ return o < n ? p[o] : 0; }
unsigned int u16le(const unsigned char* p, std::size_t n, std::size_t o)
{ return (o + 1 < n) ? (p[o] | (static_cast<unsigned int>(p[o + 1]) << 8)) : 0; }
unsigned int u32le(const unsigned char* p, std::size_t n, std::size_t o)
{
    if (o + 3 >= n) return 0;
    return p[o] | (static_cast<unsigned int>(p[o + 1]) << 8) |
           (static_cast<unsigned int>(p[o + 2]) << 16) |
           (static_cast<unsigned int>(p[o + 3]) << 24);
}
int i32le(const unsigned char* p, std::size_t n, std::size_t o)
{ return static_cast<int>(u32le(p, n, o)); }

bool getRaw(const osgS57::I8211::RecordDef& rec, const std::string& tag,
            const unsigned char*& data, std::size_t& size)
{
    const osgS57::I8211::FieldDef* f = rec.find(tag);
    if (!f || !f->data || f->size == 0) return false;
    data = f->data; size = f->size;
    if (size > 0 && data[size - 1] == kFT) --size;   // field terminator is included
    return true;
}

std::string trimRightSpaces(std::string s)
{
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0' || s.back() == '\r'))
        s.pop_back();
    return s;
}

std::map<int, std::string> parseCodeTable(const unsigned char* data, std::size_t size)
{
    // Repeating (A, b12): UT-terminated name followed by 2-byte LE code.
    std::map<int, std::string> out;
    std::size_t i = 0;
    while (i < size)
    {
        std::size_t ut = i;
        while (ut < size && data[ut] != kUT) ++ut;
        if (ut >= size) break;
        int code = static_cast<int>(u16le(data, size, ut + 1));
        out[code] = std::string(reinterpret_cast<const char*>(data + i), ut - i);
        i = ut + 3;
    }
    return out;
}

std::vector<Attribute> parseAttrs(const unsigned char* data, std::size_t size,
                                  const std::map<int, std::string>& attrCodes)
{
    // Repeating (3b12, b11, A): NATC, ATIX, PAIX, ATIN, UT-terminated ATVL.
    std::vector<Attribute> out;
    std::size_t i = 0;
    while (i + 7 <= size)
    {
        Attribute a;
        a.code = static_cast<int>(u16le(data, size, i));
        a.atix = static_cast<int>(u16le(data, size, i + 2));
        a.paix = static_cast<int>(u16le(data, size, i + 4));
        a.atin = static_cast<int>(data[i + 6]);
        i += 7;
        std::size_t ut = i;
        while (ut < size && data[ut] != kUT) ++ut;
        a.value = trimRightSpaces(std::string(reinterpret_cast<const char*>(data + i), ut - i));
        i = (ut < size) ? ut + 1 : ut;
        std::map<int, std::string>::const_iterator it = attrCodes.find(a.code);
        a.name = (it != attrCodes.end()) ? it->second : ("A" + std::to_string(a.code));
        out.push_back(a);
    }
    return out;
}

void appendPointUnique(std::vector<Point>& out, const Point& p)
{
    if (!out.empty())
    {
        const Point& b = out.back();
        if (std::fabs(b.lon - p.lon) < 1e-12 && std::fabs(b.lat - p.lat) < 1e-12 &&
            std::fabs(b.depth - p.depth) < 1e-12)
            return;
    }
    out.push_back(p);
}

void appendPoints(std::vector<Point>& out, const std::vector<Point>& in, bool reverse)
{
    if (!reverse)
    {
        for (const Point& p : in) appendPointUnique(out, p);
    }
    else
    {
        for (std::vector<Point>::const_reverse_iterator it = in.rbegin();
             it != in.rend(); ++it) appendPointUnique(out, *it);
    }
}

}  // namespace

void Dataset::expandBounds(double lon, double lat)
{
    if (lon < lonMin) lonMin = lon;
    if (lon > lonMax) lonMax = lon;
    if (lat < latMin) latMin = lat;
    if (lat > latMax) latMax = lat;
    haveGeo = true;
}

bool isS101Dataset(const osgS57::I8211::Iso8211Reader& rdr)
{
    // S-57 has no FTCS (feature type code table) field in its DDR.
    return rdr.findFieldDefn("FTCS") != NULL;
}

Dataset parse(const osgS57::I8211::Iso8211Reader& rdr)
{
    using namespace osgS57::I8211;
    Dataset ds;
    if (!rdr.isOpen()) return ds;

    std::size_t n = rdr.recordCount();
    for (std::size_t ri = 0; ri < n; ++ri)
    {
        const RecordDef& rec = rdr.record(ri);

        // ---- code tables -------------------------------------------------
        const unsigned char* data = NULL; std::size_t size = 0;
        if (getRaw(rec, "FTCS", data, size)) ds.featureCodes = parseCodeTable(data, size);
        if (getRaw(rec, "ATCS", data, size)) ds.attrCodes = parseCodeTable(data, size);
        if (getRaw(rec, "ITCS", data, size)) ds.infoCodes = parseCodeTable(data, size);

        // ---- dataset header ---------------------------------------------
        if (rec.find("DSID"))
        {
            bool ok = false;
            std::string v = rdr.stringSubfield(rec, "DSID", 0, "DSNM", 0, &ok);
            if (ok) ds.name = trimRightSpaces(v);
            v = rdr.stringSubfield(rec, "DSID", 0, "DSED", 0, &ok);
            if (ok) ds.edition = trimRightSpaces(v);
            v = rdr.stringSubfield(rec, "DSID", 0, "PRSP", 0, &ok);
            if (ok) ds.productSpec = trimRightSpaces(v);
            v = rdr.stringSubfield(rec, "DSID", 0, "PRED", 0, &ok);
            if (ok) ds.productVersion = trimRightSpaces(v);
        }
        if (getRaw(rec, "DSSI", data, size) && size >= 36)
        {
            unsigned int cmfx = u32le(data, size, 24);
            unsigned int cmfy = u32le(data, size, 28);
            unsigned int cmfz = u32le(data, size, 32);
            if (cmfx > 0) ds.cmfx = cmfx;
            if (cmfy > 0) ds.cmfy = cmfy;
            if (cmfz > 0) ds.cmfz = cmfz;
        }

        // ---- spatial records --------------------------------------------
        if (rec.find("PRID"))
        {
            const unsigned char* id = NULL; std::size_t idSize = 0;
            const unsigned char* c = NULL; std::size_t cSize = 0;
            if (getRaw(rec, "PRID", id, idSize) && idSize >= 8 && getRaw(rec, "C2IT", c, cSize) && cSize >= 8)
            {
                PointRec p;
                p.rcid = u32le(id, idSize, 1);
                p.pt.lat = static_cast<double>(i32le(c, cSize, 0)) / ds.cmfy;
                p.pt.lon = static_cast<double>(i32le(c, cSize, 4)) / ds.cmfx;
                ds.points[p.rcid] = p;
                ds.expandBounds(p.pt.lon, p.pt.lat);
            }
        }
        else if (rec.find("MRID"))
        {
            const unsigned char* id = NULL; std::size_t idSize = 0;
            const unsigned char* c = NULL; std::size_t cSize = 0;
            if (getRaw(rec, "MRID", id, idSize) && idSize >= 8 && getRaw(rec, "C3IL", c, cSize) && cSize >= 13)
            {
                MultiRec m;
                m.rcid = u32le(id, idSize, 1);
                std::size_t body = 1;   // leading VCID b11
                for (; body + 12 <= cSize; body += 12)
                {
                    Point p;
                    p.lat = static_cast<double>(i32le(c, cSize, body)) / ds.cmfy;
                    p.lon = static_cast<double>(i32le(c, cSize, body + 4)) / ds.cmfx;
                    p.depth = static_cast<double>(i32le(c, cSize, body + 8)) / ds.cmfz;
                    p.hasDepth = true;
                    m.points.push_back(p);
                    ds.expandBounds(p.lon, p.lat);
                }
                ds.multis[m.rcid] = m;
            }
        }
        else if (rec.find("CRID"))
        {
            const unsigned char* id = NULL; std::size_t idSize = 0;
            if (getRaw(rec, "CRID", id, idSize) && idSize >= 8)
            {
                CurveRec cr;
                cr.rcid = u32le(id, idSize, 1);
                const unsigned char* p = NULL; std::size_t pSize = 0;
                if (getRaw(rec, "PTAS", p, pSize))
                {
                    for (std::size_t o = 0; o + 6 <= pSize; o += 6)
                    {
                        unsigned int rrid = u32le(p, pSize, o + 1);
                        int topi = static_cast<int>(u8at(p, pSize, o + 5));
                        if (topi == 1) cr.beginRcid = rrid;
                        else if (topi == 2) cr.endRcid = rrid;
                    }
                }
                const unsigned char* c = NULL; std::size_t cSize = 0;
                if (getRaw(rec, "C2IL", c, cSize))
                {
                    for (std::size_t o = 0; o + 8 <= cSize; o += 8)
                    {
                        Point pt;
                        pt.lat = static_cast<double>(i32le(c, cSize, o)) / ds.cmfy;
                        pt.lon = static_cast<double>(i32le(c, cSize, o + 4)) / ds.cmfx;
                        cr.interior.push_back(pt);
                        ds.expandBounds(pt.lon, pt.lat);
                    }
                }
                ds.curves[cr.rcid] = cr;
            }
        }
        else if (rec.find("CCID"))
        {
            const unsigned char* id = NULL; std::size_t idSize = 0;
            if (getRaw(rec, "CCID", id, idSize) && idSize >= 8)
            {
                CompositeRec cc;
                cc.rcid = u32le(id, idSize, 1);
                const unsigned char* u = NULL; std::size_t uSize = 0;
                if (getRaw(rec, "CUCO", u, uSize))
                {
                    for (std::size_t o = 0; o + 6 <= uSize; o += 6)
                    {
                        CompositeRec::Member m;
                        m.rcid = u32le(u, uSize, o + 1);
                        m.ornt = static_cast<int>(u8at(u, uSize, o + 5));
                        cc.members.push_back(m);
                    }
                }
                ds.composites[cc.rcid] = cc;
            }
        }
        else if (rec.find("SRID"))
        {
            const unsigned char* id = NULL; std::size_t idSize = 0;
            if (getRaw(rec, "SRID", id, idSize) && idSize >= 8)
            {
                SurfaceRec sr;
                sr.rcid = u32le(id, idSize, 1);
                const unsigned char* r = NULL; std::size_t rSize = 0;
                if (getRaw(rec, "RIAS", r, rSize))
                {
                    for (std::size_t o = 0; o + 8 <= rSize; o += 8)
                    {
                        SurfaceRec::RingRef rr;
                        rr.kind = static_cast<int>(u8at(r, rSize, o));
                        rr.rcid = u32le(r, rSize, o + 1);
                        rr.ornt = static_cast<int>(u8at(r, rSize, o + 5));
                        rr.usag = static_cast<int>(u8at(r, rSize, o + 6));
                        sr.rings.push_back(rr);
                    }
                }
                ds.surfaces[sr.rcid] = sr;
            }
        }
        // ---- feature records --------------------------------------------
        else if (rec.find("FRID"))
        {
            const unsigned char* id = NULL; std::size_t idSize = 0;
            if (!getRaw(rec, "FRID", id, idSize) || idSize < 10) continue;
            FeatureRec f;
            f.rcid = u32le(id, idSize, 1);
            f.nftc = u16le(id, idSize, 5);
            f.version = static_cast<int>(u16le(id, idSize, 7));
            f.ruin = static_cast<int>(u8at(id, idSize, 9));
            std::map<int, std::string>::const_iterator fc = ds.featureCodes.find(static_cast<int>(f.nftc));
            f.className = (fc != ds.featureCodes.end()) ? fc->second : ("F" + std::to_string(f.nftc));

            const unsigned char* a = NULL; std::size_t aSize = 0;
            if (getRaw(rec, "ATTR", a, aSize)) f.attrs = parseAttrs(a, aSize, ds.attrCodes);

            // Collect every SPAS field (writers may split associations across fields).
            for (std::size_t fi = 0; fi < rec.fields.size(); ++fi)
            {
                const FieldDef& fld = rec.fields[fi];
                if (!fld.defn || fld.defn->tag != "SPAS" || !fld.data) continue;
                const unsigned char* s = fld.data; std::size_t sSize = fld.size;
                if (sSize > 0 && s[sSize - 1] == kFT) --sSize;
                for (std::size_t o = 0; o + 15 <= sSize; o += 15)
                {
                    SpatialRef sr;
                    sr.kind = static_cast<int>(u8at(s, sSize, o));
                    sr.rcid = u32le(s, sSize, o + 1);
                    sr.ornt = static_cast<int>(u8at(s, sSize, o + 5));
                    f.spas.push_back(sr);
                }
            }
            // MASK: repeating 7-byte (RRNM, RRID, MIND, MUIN); join by RRID.
            for (std::size_t fi = 0; fi < rec.fields.size(); ++fi)
            {
                const FieldDef& fld = rec.fields[fi];
                if (!fld.defn || fld.defn->tag != "MASK" || !fld.data) continue;
                const unsigned char* s = fld.data; std::size_t sSize = fld.size;
                if (sSize > 0 && s[sSize - 1] == kFT) --sSize;
                for (std::size_t o = 0; o + 7 <= sSize; o += 7)
                {
                    unsigned int rrid = u32le(s, sSize, o + 1);
                    int mind = static_cast<int>(u8at(s, sSize, o + 5));
                    for (SpatialRef& sp : f.spas)
                        if (sp.rcid == rrid) sp.mask = mind;
                }
            }
            ds.features.push_back(f);
        }
    }
    ds.loaded = true;
    return ds;
}

std::vector<Point> curvePoints(const Dataset& ds, const CurveRec& c)
{
    std::vector<Point> out;
    std::map<unsigned int, PointRec>::const_iterator b = ds.points.find(c.beginRcid);
    if (b != ds.points.end()) appendPointUnique(out, b->second.pt);
    for (const Point& p : c.interior) appendPointUnique(out, p);
    std::map<unsigned int, PointRec>::const_iterator e = ds.points.find(c.endRcid);
    if (e != ds.points.end()) appendPointUnique(out, e->second.pt);
    return out;
}

std::vector<Point> compositePoints(const Dataset& ds, const CompositeRec& c, int outerOrnt)
{
    std::vector<Point> out;
    // Reversing a composite curve reverses the member order AND each member's
    // own orientation; flipping each member in place would break continuity.
    bool reverseAll = (outerOrnt == 2);
    for (std::size_t idx = 0; idx < c.members.size(); ++idx)
    {
        const CompositeRec::Member& m = reverseAll
            ? c.members[c.members.size() - 1 - idx] : c.members[idx];
        std::map<unsigned int, CurveRec>::const_iterator it = ds.curves.find(m.rcid);
        if (it == ds.curves.end()) continue;
        bool flip = (reverseAll != (m.ornt == 2));
        appendPoints(out, curvePoints(ds, it->second), flip);
    }
    return out;
}

std::vector<Ring> surfaceRings(const Dataset& ds, const SurfaceRec& s)
{
    std::vector<Ring> out;
    for (const SurfaceRec::RingRef& rr : s.rings)
    {
        std::vector<Point> pts;
        if (rr.kind == 120)
        {
            std::map<unsigned int, CurveRec>::const_iterator it = ds.curves.find(rr.rcid);
            if (it != ds.curves.end()) pts = curvePoints(ds, it->second);
        }
        else if (rr.kind == 125)
        {
            std::map<unsigned int, CompositeRec>::const_iterator it = ds.composites.find(rr.rcid);
            if (it != ds.composites.end()) pts = compositePoints(ds, it->second, rr.ornt);
        }
        if (pts.empty()) continue;
        bool flip = (rr.kind == 120 && rr.ornt == 2);
        if (flip) std::reverse(pts.begin(), pts.end());
        // Strip closing duplicate point; set closed flag separately.
        bool closed = pts.size() >= 3 &&
            std::fabs(pts.front().lon - pts.back().lon) < 1e-12 &&
            std::fabs(pts.front().lat - pts.back().lat) < 1e-12;
        if (closed) pts.pop_back();
        if (pts.size() < 2) continue;
        Ring ring;
        ring.pts = pts;
        ring.usag = rr.usag ? rr.usag : 1;
        ring.closed = closed;
        out.push_back(ring);
    }
    return out;
}

}  // namespace osgS101
