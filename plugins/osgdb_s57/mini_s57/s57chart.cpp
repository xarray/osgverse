// ============================================================================
// osgS57/src/s57chart.cpp
// ============================================================================
#include "s57chart.h"

#include <cctype>
#include <cmath>

namespace osgS57 {
namespace S57 {

namespace {
long long optInt(const I8211::Iso8211Reader& rdr, const I8211::RecordDef& rec,
                 const char* tag, const char* sub, bool& ok) {
    return rdr.intSubfield(rec, tag, 0, sub, 0, &ok);
}
std::string optStr(const I8211::Iso8211Reader& rdr,
                   const I8211::RecordDef& rec, const char* tag,
                   const char* sub, bool& ok) {
    return rdr.stringSubfield(rec, tag, 0, sub, 0, &ok);
}
}  // namespace

DatasetParameters readDspm(const I8211::Iso8211Reader& rdr,
                           const I8211::RecordDef& rec) {
    DatasetParameters p;
    bool ok = false;
    optInt(rdr, rec, "DSPM", "RCNM", ok);
    if (!ok) return p;  // no DSPM field

    p.present = true;
    p.rcnm = rdr.intSubfield(rec, "DSPM", 0, "RCNM", 0, &ok);
    p.rcid = rdr.intSubfield(rec, "DSPM", 0, "RCID", 0, &ok);
    p.hdat = rdr.intSubfield(rec, "DSPM", 0, "HDAT", 0, &ok);
    p.vdat = rdr.intSubfield(rec, "DSPM", 0, "VDAT", 0, &ok);
    p.sdat = rdr.intSubfield(rec, "DSPM", 0, "SDAT", 0, &ok);
    p.cscl = rdr.intSubfield(rec, "DSPM", 0, "CSCL", 0, &ok);
    p.duni = rdr.intSubfield(rec, "DSPM", 0, "DUNI", 0, &ok);
    p.huni = rdr.intSubfield(rec, "DSPM", 0, "HUNI", 0, &ok);
    p.puni = rdr.intSubfield(rec, "DSPM", 0, "PUNI", 0, &ok);
    p.coun = rdr.intSubfield(rec, "DSPM", 0, "COUN", 0, &ok);
    p.comf = rdr.intSubfield(rec, "DSPM", 0, "COMF", 0, &ok);
    p.somf = rdr.intSubfield(rec, "DSPM", 0, "SOMF", 0, &ok);
    p.comt = rdr.stringSubfield(rec, "DSPM", 0, "COMT", 0, &ok);
    return p;
}

std::vector<ChartPoint> spatialCoordinates(const I8211::Iso8211Reader& rdr,
                                           const I8211::RecordDef& rec,
                                           const DatasetParameters& dspm) {
    std::vector<ChartPoint> pts;
    double sx = dspm.positionScale();
    double sd = dspm.soundingScale();

    for (const char* tag : {"SG3D", "SG2D"}) {
        const I8211::FieldDefn* defn = rdr.fieldDefns().empty() ? nullptr
                                   : rdr.findFieldDefn(tag);
        if (!defn) continue;
        const I8211::FieldDef* fld = rec.find(tag);
        if (!fld) continue;

        // is the group actually laid out as YCOO/XCOO(/VE3D)?
        bool hasX = defn->findSubfield("XCOO") != nullptr;
        bool hasY = defn->findSubfield("YCOO") != nullptr;
        bool hasZ = defn->findSubfield("VE3D") != nullptr;
        if (!hasX || !hasY) continue;

        int reps = rdr.repeatCount(*fld);
        for (int k = 0; k < reps; ++k) {
            ChartPoint pt;
            bool ok = false;
            long long x = rdr.intSubfield(rec, tag, 0, "XCOO", k, &ok);
            if (!ok) continue;
            long long y = rdr.intSubfield(rec, tag, 0, "YCOO", k, &ok);
            if (!ok) continue;
            pt.lon = static_cast<double>(x) / sx;
            pt.lat = static_cast<double>(y) / sx;
            if (hasZ) {
                pt.depth = static_cast<double>(
                               rdr.intSubfield(rec, tag, 0, "VE3D", k, &ok)) /
                           sd;
                pt.hasDepth = ok;
            }
            pt.valid = true;
            pts.push_back(pt);
        }
        if (!pts.empty()) break;  // only one coordinate field per record
    }
    return pts;
}

namespace {

void appendUtf8(unsigned int cp, std::string& out) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

static const unsigned short k_cp1251_hi[128] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021,
    0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0xFFFD, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7,
    0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7,
    0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
    0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
    0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
    0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
    0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F,
};
static const unsigned short k_cp1250_hi[128] = {
    0x20AC, 0xFFFD, 0x201A, 0xFFFD, 0x201E, 0x2026, 0x2020, 0x2021,
    0xFFFD, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179,
    0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0xFFFD, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A,
    0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7,
    0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
    0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
    0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C,
    0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7,
    0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
    0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7,
    0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
    0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7,
    0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
    0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7,
    0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};

std::string lowerAscii(const std::string& s) {
    std::string r = s;
    for (auto& c : r)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

std::string decode8Bit(const uint8_t* p, std::size_t n, const std::string& enc) {
    std::string e = lowerAscii(enc);
    int table = 0;
    if (e == "cp1251" || e == "windows-1251" || e == "x-cp1251") table = 1;
    else if (e == "cp1250" || e == "windows-1250" || e == "x-cp1250") table = 2;
    std::string out;
    out.reserve(n * 2);
    for (std::size_t i = 0; i < n; ++i) {
        unsigned int c = p[i];
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (table == 1) appendUtf8(k_cp1251_hi[c - 0x80], out);
        else if (table == 2) appendUtf8(k_cp1250_hi[c - 0x80], out);
        else appendUtf8(c, out);   // ISO 8859-1 / default
    }
    return out;
}

bool isDelBytes(const uint8_t* p, std::size_t n) {
    if (n == 0) return false;
    std::size_t s = n;
    if ((s % 2 == 1) && p[s - 1] == 0x00) --s;   // level-2 terminator remnant
    if (s >= 2 && (s % 2 == 0)) {
        bool allPairs = true;
        for (std::size_t i = 0; i < s; i += 2) {
            const bool pair = (p[i] == 0x00 && p[i + 1] == 0x7F) ||
                              (p[i] == 0x7F && p[i + 1] == 0x00);
            if (!pair) { allPairs = false; break; }
        }
        if (allPairs) return true;
    }
    for (std::size_t i = 0; i < n; ++i)
        if (p[i] != 0x7F) return false;
    return true;
}

// Detect UCS-2 fields even when a producer left NALL/AALL at 0 (reported on
// real ENCs).  A UTF-16 unit terminator is 1F 00, and values have even length.
bool isDoubleByteField(const uint8_t* data, std::size_t size, int lexical) {
    if (lexical == 2) return true;
    std::size_t off = 0;
    int values = 0;
    bool sawNul = false;
    while (off + 2 <= size) {
        if (data[off] == 0x1E || data[off] == 0x1F) break;
        off += 2;   // ATTL is always 2 bytes LE
        std::size_t end = off;
        while (end < size && data[end] != 0x1F && data[end] != 0x1E) ++end;
        if (end >= size || data[end] != 0x1F) break;
        if (((end - off) % 2) != 0) return false;
        ++values;
        if (end + 1 >= size) break;
        if (data[end + 1] == 0x00) sawNul = true;
        else return false;
        off = end + 2;
        if (off < size && (data[off] == 0x1E || data[off] == 0x00)) break;
    }
    return values > 0 && sawNul;
}

std::vector<AttributeInstance> parseAttrField(
    const I8211::FieldDef* fld, int lexical, const std::string& enc,
    bool national, bool keepDelete)
{
    std::vector<AttributeInstance> out;
    if (!fld || !fld->data || fld->size < 2) return out;
    const uint8_t* data = fld->data;
    const std::size_t size = fld->size;
    const bool dbl = isDoubleByteField(data, size, lexical);
    std::size_t off = 0;
    while (off + 2 <= size) {
        if (data[off] == 0x1E) break;                 // field terminator
        if (data[off] == 0x1F) { ++off; continue; }   // stray unit terminator
        const long long code = static_cast<long long>(data[off]) |
                               (static_cast<long long>(data[off + 1]) << 8);
        off += 2;
        if (off >= size || data[off] == 0x1E) break;

        if (dbl) {
            std::string val;
            std::size_t consumed = off;
            bool any = false, allDel = true;
            while (off + 2 <= size) {
                unsigned int u = static_cast<unsigned int>(data[off]) |
                                 (static_cast<unsigned int>(data[off + 1]) << 8);
                off += 2;
                if (u == 0x001F || u == 0x001E) { consumed = off; break; }
                any = true;
                if (!(u == 0x007F || u == 0x7F00)) allDel = false;
                if (u >= 0xD800 && u <= 0xDBFF && off + 2 <= size) {
                    unsigned int u2 = static_cast<unsigned int>(data[off]) |
                                      (static_cast<unsigned int>(data[off + 1]) << 8);
                    if (u2 >= 0xDC00 && u2 <= 0xDFFF) {
                        off += 2;
                        unsigned int cp = 0x10000 + ((u - 0xD800) << 10) +
                                          (u2 - 0xDC00);
                        appendUtf8(cp, val);
                        consumed = off;
                        continue;
                    }
                }
                appendUtf8(u, val);
                consumed = off;
            }
            off = consumed;
            if (!any) continue;                       // empty ATVL = absent
            if (allDel) {
                if (keepDelete) {
                    AttributeInstance a; a.code = code; a.value = "\x7f";
                    a.national = national; a.isDelete = true;
                    out.push_back(a);
                }
                continue;
            }
            AttributeInstance a; a.code = code; a.value = val;
            a.national = national; out.push_back(a);
        } else {
            const std::size_t start = off;
            while (off < size && data[off] != 0x1F && data[off] != 0x1E) ++off;
            const std::size_t len = off - start;
            if (off < size && data[off] == 0x1F) ++off;
            if (len == 0) continue;                   // empty ATVL = absent
            if (isDelBytes(data + start, len)) {
                if (keepDelete) {
                    AttributeInstance a; a.code = code; a.value = "\x7f";
                    a.national = national; a.isDelete = true;
                    out.push_back(a);
                }
                continue;
            }
            AttributeInstance a; a.code = code;
            a.value = decode8Bit(data + start, len, enc);
            a.national = national; out.push_back(a);
        }
    }
    return out;
}

}  // namespace

void readDssi(const I8211::Iso8211Reader& rdr, const I8211::RecordDef& rec,
              DatasetParameters& p) {
    bool ok = false;
    long long v = rdr.intSubfield(rec, "DSSI", 0, "NALL", 0, &ok);
    if (ok) p.nall = v;
    v = rdr.intSubfield(rec, "DSSI", 0, "AALL", 0, &ok);
    if (ok) p.aall = v;
}

std::vector<AttributeInstance> readAttributes(
    const I8211::Iso8211Reader& rdr, const I8211::RecordDef& rec,
    const DatasetParameters& dspm, bool keepDelete) {
    std::vector<AttributeInstance> out;
    // Parse from the raw field bytes: the generic ISO8211 text path splits on
    // single-byte 0x1F/0x1E terminators and would desync on UCS-2 values.
    const I8211::FieldDef* attf = rec.find("ATTF");
    if (attf) {
        std::vector<AttributeInstance> at =
            parseAttrField(attf, static_cast<int>(dspm.aall),
                           dspm.textEncoding, false, keepDelete);
        out.insert(out.end(), at.begin(), at.end());
    }
    const I8211::FieldDef* natf = rec.find("NATF");
    if (natf) {
        std::vector<AttributeInstance> nt =
            parseAttrField(natf, static_cast<int>(dspm.nall),
                           dspm.textEncoding, true, keepDelete);
        // ATTF wins on a code repeated by NATF.
        for (const AttributeInstance& n : nt) {
            bool dup = false;
            for (const AttributeInstance& a : out)
                if (a.code == n.code) { dup = true; break; }
            if (!dup) out.push_back(n);
        }
    }
    (void)rdr;
    return out;
}

AttrType classifyAttribute(const std::string& v) {
    if (v.empty()) return AttrType::Text;
    size_t i = (v[0] == '+' || v[0] == '-') ? 1 : 0;
    if (i >= v.size()) return AttrType::Text;
    bool digits = false, dot = false;
    for (; i < v.size(); ++i) {
        char c = v[i];
        if (c >= '0' && c <= '9') { digits = true; continue; }
        if (c == '.' && !dot) { dot = true; continue; }
        return AttrType::Text;   // anything else (space, comma, ...) = text
    }
    if (!digits) return AttrType::Text;   // ".", "-.", ...
    return dot ? AttrType::Real : AttrType::Integer;
}

bool attributeAsDouble(const std::string& v, double& out) {
    if (classifyAttribute(v) == AttrType::Text) return false;
    out = strtod(v.c_str(), nullptr);
    return true;
}

double wrapLon180(double lonDiff) {
    // (dl + 180) may itself overflow the range at |dl| > 540 deg, so use
    // fmod first; ENC cells never span more than a few degrees anyway.
    double dl = fmod(lonDiff + 180.0, 360.0);
    if (dl <= 0.0) dl += 360.0;
    return dl - 180.0;
}

MolodenskyParams molodenskyForHdat(long long hdat) {
    MolodenskyParams p;
    // HDAT=2 is WGS-84 (S-57 Appendix A / ENC UOC).  Unknown codes are left
    // as identity too; callers warn, wrong conversion is worse than none.
    if (hdat == 0 || hdat == 2) return p;
    p.identity = false;
    // Classic geodetic datums still seen in legacy paper-chart-derived ENCs.
    // (Ellipsoid + published 3-parameter shifts to WGS-84, h=0.)
    switch (hdat) {
    case 1:   // WGS-72
        p.a = 6378135.0; p.rf = 298.26; p.dx = 0.0; p.dy = 0.0; p.dz = 4.5;
        break;
    case 5:   // NAD-27 (Clarke 1866)
        p.a = 6378206.4; p.rf = 294.9786982;
        p.dx = -8.0; p.dy = 160.0; p.dz = 176.0;
        break;
    case 6:   // NAD-83 (GRS 80) -- effectively WGS-84
        p.a = 6378137.0; p.rf = 298.257222101; p.dx = 0.0; p.dy = 0.0; p.dz = 0.0;
        break;
    case 7:   // Tokyo (Bessel 1841)
        p.a = 6377397.155; p.rf = 299.1528128;
        p.dx = -148.0; p.dy = 507.0; p.dz = 685.0;
        break;
    case 20:  // European 1950 (Hayford/International 1924)
        p.a = 6378388.0; p.rf = 297.0;
        p.dx = -87.0; p.dy = -96.0; p.dz = -120.0;
        break;
    default:  // keep identity; caller warns about unconverted data
        p.identity = true;
        p.known = false;
        break;
    }
    return p;
}

void molodenskyToWGS84(const MolodenskyParams& p,
                       double lonDeg, double latDeg,
                       double& lonOutDeg, double& latOutDeg) {
    if (p.identity) { lonOutDeg = lonDeg; latOutDeg = latDeg; return; }

    const double D2R = 3.14159265358979323846 / 180.0;
    const double R2D = 180.0 / 3.14159265358979323846;
    double lam = lonDeg * D2R, phi = latDeg * D2R, h = 0.0;
    double f = 1.0 / p.rf, e2 = f * (2.0 - f);

    // local ellipsoid -> ECEF
    double sinPhi = sin(phi), cosPhi = cos(phi);
    double N = p.a / sqrt(1.0 - e2 * sinPhi * sinPhi);
    double X = (N + h) * cosPhi * cos(lam);
    double Y = (N + h) * cosPhi * sin(lam);
    double Z = (N * (1.0 - e2) + h) * sinPhi;

    // datum shift
    X += p.dx; Y += p.dy; Z += p.dz;

    // ECEF -> geodetic on the WGS-84 ellipsoid (closed-form Bowring)
    double aW = 6378137.0, fW = 1.0 / 298.257223563, e2W = fW * (2.0 - fW);
    double r = sqrt(X * X + Y * Y);
    double theta = atan2(Z * aW, r * aW * (1.0 - e2W));
    double latW = atan2(Z + aW * e2W * sin(theta) * sin(theta) * sin(theta),
                        r - e2W * aW * cos(theta) * cos(theta) * cos(theta));
    double lonW = atan2(Y, X);
    // points shifted across a pole are not a real ENC scenario; lon stays
    // un-wrapped here, the caller applies wrapLon180() as needed
    lonOutDeg = lonW * R2D;
    latOutDeg = latW * R2D;
}

int recordRcnm(const I8211::Iso8211Reader& rdr,
               const I8211::RecordDef& rec) {
    // features and spatial vectors carry RCNM in FRID/VRID
    for (const char* tag : {"FRID", "VRID"}) {
        const I8211::FieldDefn* defn = rdr.findFieldDefn(tag);
        if (!defn) continue;
        const I8211::FieldDef* fld = rec.find(tag);
        if (!fld || !defn->findSubfield("RCNM")) continue;
        bool ok = false;
        int v = static_cast<int>(
            rdr.intSubfield(rec, tag, 0, "RCNM", 0, &ok));
        if (ok) return v;
    }
    // general exchange records (DSID/DSPM ...) identify themselves by tag
    if (rec.find("DSID")) return RCNM_DSID;
    if (rec.find("DSPM")) return RCNM_DSPM;
    if (rec.find("CATD")) return RCNM_CATD;
    return 0;
}

}  // namespace S57
}  // namespace osgS57
