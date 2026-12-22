// ============================================================================
// osgS57::S101 -- native S-101 (S-100 Part 10a ISO 8211) reader.
//
// S-101 reuses the ISO/IEC 8211 container but carries the S-100 General
// Feature Model records (PRID/CRID/CCID/SRID/FRID, in-band FTCS/ATCS code
// tables, complex attributes).  This module decodes the records and exposes
// geometry helpers; ReaderWriterS57 converts them into OSG features.
// ============================================================================
#pragma once

#include "../mini_s57/iso8211.h"

#include <map>
#include <string>
#include <vector>

namespace osgS101 {

struct Point
{
    double lon = 0.0, lat = 0.0, depth = 0.0;
    bool hasDepth = false;
};

struct Attribute
{
    int code = 0;
    int atix = 0, paix = 0, atin = 0;
    std::string name;    // resolved via the dataset ATCS table
    std::string value;   // UTF-8 text
};

struct SpatialRef
{
    int kind = 0;        // RRNM: 110 point, 115 multipoint, 120 curve, 125 composite, 130 surface
    unsigned int rcid = 0;
    int ornt = 0;        // 1 forward, 2 reverse
    int usag = 0;        // from RIAS: 1 exterior, 2 interior, 3 truncated
    int mask = 0;        // from MASK: 1 masked, 2 show
};

struct FeatureRec
{
    unsigned int rcid = 0;
    unsigned int nftc = 0;
    std::string className;
    int ruin = 1, version = 1;
    std::vector<Attribute> attrs;
    std::vector<SpatialRef> spas;
};

struct PointRec { unsigned int rcid = 0; Point pt; };
struct MultiRec { unsigned int rcid = 0; std::vector<Point> points; };

struct CurveRec
{
    unsigned int rcid = 0;
    unsigned int beginRcid = 0, endRcid = 0;
    std::vector<Point> interior;   // lon/lat of C2IL vertices
};

struct CompositeRec
{
    struct Member { unsigned int rcid = 0; int ornt = 0; };
    unsigned int rcid = 0;
    std::vector<Member> members;
};

struct SurfaceRec
{
    struct RingRef { int kind = 0; unsigned int rcid = 0; int ornt = 0, usag = 0; };
    unsigned int rcid = 0;
    std::vector<RingRef> rings;
};

struct Dataset
{
    bool loaded = false;
    double cmfx = 1e7, cmfy = 1e7, cmfz = 10.0;
    std::string name, edition, productSpec, productVersion;

    std::map<int, std::string> featureCodes;   // FTCS
    std::map<int, std::string> attrCodes;      // ATCS
    std::map<int, std::string> infoCodes;      // ITCS

    std::vector<FeatureRec> features;
    std::map<unsigned int, PointRec> points;
    std::map<unsigned int, MultiRec> multis;
    std::map<unsigned int, CurveRec> curves;
    std::map<unsigned int, CompositeRec> composites;
    std::map<unsigned int, SurfaceRec> surfaces;

    double lonMin = 1e9, lonMax = -1e9, latMin = 1e9, latMax = -1e9;
    bool haveGeo = false;

    void expandBounds(double lon, double lat);
};

// True when the ISO8211 reader's DDR declares the S-101 FTCS table.
bool isS101Dataset(const osgS57::I8211::Iso8211Reader& rdr);
// Parse an S-101 base dataset into lon/lat records (no S-57 surrogate).
Dataset parse(const osgS57::I8211::Iso8211Reader& rdr);

// Resolve curve / composite-curve coordinates (lon/lat, including node endpoints).
std::vector<Point> curvePoints(const Dataset& ds, const CurveRec& c);
std::vector<Point> compositePoints(const Dataset& ds, const CompositeRec& c,
                                   int outerOrnt = 1);

// Resolve a surface's ring references into closed/open point loops.
struct Ring
{
    std::vector<Point> pts;
    int usag = 1;
    bool closed = false;
};
std::vector<Ring> surfaceRings(const Dataset& ds, const SurfaceRec& s);

}  // namespace osgS101
