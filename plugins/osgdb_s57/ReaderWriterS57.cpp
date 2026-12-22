#include <osg/io_utils>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <osg/ValueObject>
#include <osg/TriangleIndexFunctor>
#include <osg/MatrixTransform>
#include <osg/Geometry>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <osgUtil/Tessellator>

#include <pipeline/Drawer2D.h>
#include <readerwriter/FeatureDefinition.h>
#include "mini_s57/iso8211.h"
#include "mini_s57/s57chart.h"
#include "mini_s57/s57catalog.h"
#include "mini_s101/s101chart.h"

namespace osgS57
{
    // ---------------------------------------------------------------------------
    // S-57 pointers are stored as 40-bit binary "NAME" values:
    //     byte 0  : RCNM of the referenced record (110/120 node, 130 edge, 140 face)
    //     bytes1-4: RCID, little endian
    // ---------------------------------------------------------------------------
    struct SRef
    {
        int kind = 0;           // RCNM code of the referenced record
        long long rcid = 0;     // RCID inside that record class
        int topi = 0;           // VRPT topology indicator (1=begin,2=end ...)
        int ornt = 0;           // FSPT orientation (1=forward, 2=reverse, 3=undef)
        int usag = 0;           // FSPT usage (1=exterior, 2=interior, 3=truncated exterior)
        int mask = 0;           // FSPT masking (1=not drawn, 2=show)
        bool valid() const { return kind >= 100 && rcid >= 0; }
    };

    // One entry of an update control field (SGCC/VRPC/FSPC/FFPC):
    // UI=instruction (1 insert, 2 delete, 3 modify), IX=1-based index,
    // NC=number of affected/incoming items.
    struct UpdateCtl
    {
        int ui = 0, ix = 0, nc = 0;
    };

    // One spatial (vector) record.
    struct VecRec
    {
        int kind = 0;
        long long rcid = 0;
        std::vector<S57::ChartPoint> pts;   // decoded coordinates (degrees)
        std::vector<SRef> links;       // VRPT pointer list
        int ruin = 0;                  // update status: 1=insert, 2=delete, 3=modify
        int rver = 0;                  // record version (update chain)
        bool deleted = false;          // tombstone set by RUIN=2 update records
        bool hasSg2d = false, hasSg3d = false, hasVrpt = false;
        std::vector<UpdateCtl> sgcc, vrpc;   // indexed coordinate/pointer controls
    };

    // One feature record.
    struct FeatureRec
    {
        long long rcid = 0;
        int objl = 0, prim = 0;
        std::vector<S57::AttributeInstance> attrs;
        std::vector<SRef> refs;        // FSPT pointer list
        int ruin = 0;                  // update status: 1=insert, 2=delete, 3=modify
        int rver = 0;                  // record version (update chain)
        bool deleted = false;          // tombstone set by RUIN=2 update records
        bool hasFspt = false, hasAttf = false, hasNatf = false;
        std::vector<UpdateCtl> fspc, ffpc;   // indexed pointer controls
    };

    // Decode a 40-bit / wider binary NAME subfield into kind + RCID.
    bool decodeName(const I8211::Value& v, SRef& out)
    {
        out = SRef();
        if (!v.valid || v.type != I8211::SubfieldType::BinaryString) return false;
        static auto nib = [](unsigned char c) -> unsigned char {
            if (c >= '0' && c <= '9') return static_cast<unsigned char>(c - '0');
            if (c >= 'A' && c <= 'F') return static_cast<unsigned char>(c - 'A' + 10);
            if (c >= 'a' && c <= 'f') return static_cast<unsigned char>(c - 'a' + 10);
            return 0;
        };

        int bytes = static_cast<int>(v.hex.size()) / 2;
        if (bytes < 5) return false;   // need at least RCNM(1) + RCID(4)
        auto byteAt = [&](int i) -> int {
            unsigned char hi = nib(static_cast<unsigned char>(v.hex[2 * i]));
            unsigned char lo = nib(static_cast<unsigned char>(v.hex[2 * i + 1]));
            return (hi << 4) | lo;
        };

        out.kind = byteAt(0); out.rcid = 0;
        for (int i = 1; i < 5; ++i)
            out.rcid |= static_cast<long long>(byteAt(i)) << (8 * (i - 1));
        return out.valid();
    }

    // ---------------------------------------------------------------------------
    // local tangent-plane projection: metres around the cell centre
    // ---------------------------------------------------------------------------
    struct Projection
    {
        double lon0 = 0.0, lat0 = 0.0;
        double kx = 111194.93, ky = 111194.93;   // metres per degree
        S57::MolodenskyParams datum;             // dataset datum -> WGS-84
        bool hopaShift = false;                  // M_HOPA SHIPAM offset present
        double hopaLatDeg = 0.0, hopaLonDeg = 0.0; // WGS84 = data - this offset
        bool degreesOut = false;                 // true: x=lon, y=lat degrees

        void set(double lonMin, double latMin, double lonMax, double latMax)
        {
            lon0 = (lonMin + lonMax) * 0.5;
            lat0 = (latMin + latMax) * 0.5;
            double mPerDeg = 111194.9266445587;  // 6371000 * pi/180
            kx = mPerDeg * std::cos(lat0 * 3.141592653589793 / 180.0);
            ky = mPerDeg;
        }

        osg::Vec3 toXY(const S57::ChartPoint& p) const
        {
            // ENC vectors are referenced to DSPM.HDAT (almost always WGS-84);
            // classic legacy datums are shifted through a 3-parameter
            // Molodensky transform first.
            double lon = p.lon, lat = p.lat;
            if (!datum.identity)
                S57::molodenskyToWGS84(datum, p.lon, p.lat, lon, lat);
            if (hopaShift)
            {
                // SHIPAM stores the shift from the specified datum (WGS-84)
                // to the datum of the data; invert it to reach WGS-84.
                lat -= hopaLatDeg;
                lon -= hopaLonDeg;
            }
            if (degreesOut)
                return osg::Vec3(static_cast<float>(lon),
                                 static_cast<float>(lat), 0.0f);
            // wrap the *difference* so cells crossing the +/-180 antimeridian
            // stay contiguous instead of spanning the whole plane
            double dl = S57::wrapLon180(lon - lon0);
            return osg::Vec3(static_cast<float>(dl * kx),
                             static_cast<float>((lat - lat0) * ky), 0.0f);
        }
    };

    // ---------------------------------------------------------------------------
    // convert all spatial/feature records into a FeatureCollection
    // ---------------------------------------------------------------------------
    struct ChartData
    {
        std::vector<VecRec> recs;
        std::vector<FeatureRec> features;
        std::map<std::pair<int, long long>, int> spatialIndex; // (kind,rcid)->rec
        std::map<long long, int> featureIndex;                 // rcid->feature
        double lonMin = 1e9, lonMax = -1e9, latMin = 1e9, latMax = -1e9;
        bool haveGeo = false;

        void updateBounds(const VecRec& v)
        {
            for (const S57::ChartPoint& p : v.pts)
            {
                lonMin = std::min(lonMin, p.lon); lonMax = std::max(lonMax, p.lon);
                latMin = std::min(latMin, p.lat); latMax = std::max(latMax, p.lat);
                haveGeo = true;
            }
        }

        // deleted records stay in place as tombstones so that the indices
        // stored in spatialIndex (and in FeatureRec edge indices) stay valid
        int findSpatial(int kind, long long rcid) const
        {
            auto it = spatialIndex.find({ kind, rcid });
            if (it != spatialIndex.end())
            {
                int idx = it->second;
                if (idx >= 0 && idx < static_cast<int>(recs.size()) && !recs[idx].deleted)
                    return idx;
                return -1;
            }
            // tolerate producers that mix node classes
            if (kind == 110 || kind == 120)
                for (std::size_t i = 0; i < recs.size(); ++i)
                    if (!recs[i].deleted && recs[i].rcid == rcid &&
                        (recs[i].kind == 110 || recs[i].kind == 120))
                        return static_cast<int>(i);
            return -1;
        }

        int addVector(const VecRec& vr)
        {
            int idx = static_cast<int>(recs.size());
            recs.push_back(vr);
            spatialIndex[{vr.kind, vr.rcid}] = idx;
            updateBounds(vr);
            return idx;
        }

        int findFeature(long long rcid) const
        {
            auto it = featureIndex.find(rcid);
            if (it == featureIndex.end()) return -1;
            int idx = it->second;
            if (idx >= 0 && idx < static_cast<int>(features.size()) && !features[idx].deleted)
                return idx;
            return -1;
        }

        int addFeature(const FeatureRec& fr)
        {
            int idx = static_cast<int>(features.size());
            features.push_back(fr);
            featureIndex[fr.rcid] = idx;
            return idx;
        }

        void rebuildFeatureIndex()
        {
            featureIndex.clear();
            for (int i = 0; i < static_cast<int>(features.size()); ++i)
                if (!features[i].deleted) featureIndex[features[i].rcid] = i;
        }
    };

    // Read a repeating 5-byte update control field (SGCC/VRPC/FSPC/FFPC).
    // Subfield mnemonics differ per tag (CCUI/VPUI/FSUI/FFUI ...), so use the
    // DDR definition's first three subfields by position.
    static std::vector<UpdateCtl> readControl(const I8211::Iso8211Reader& rdr,
                                              const I8211::RecordDef& rec,
                                              const char* tag)
    {
        std::vector<UpdateCtl> out;
        const I8211::FieldDefn* defn = rdr.findFieldDefn(tag);
        const I8211::FieldDef* fld = rec.find(tag);
        if (!defn || !fld || defn->subfields.size() < 3) return out;
        const std::string nUI = defn->subfields[0].name;
        const std::string nIX = defn->subfields[1].name;
        const std::string nNC = defn->subfields[2].name;
        int reps = rdr.repeatCount(*fld);
        for (int k = 0; k < reps; ++k)
        {
            bool ok = false;
            long long ui = rdr.intSubfield(rec, tag, 0, nUI, k, &ok);
            if (!ok) continue;
            UpdateCtl c;
            c.ui = static_cast<int>(ui);
            c.ix = static_cast<int>(rdr.intSubfield(rec, tag, 0, nIX, k, &ok));
            c.nc = static_cast<int>(rdr.intSubfield(rec, tag, 0, nNC, k, &ok));
            out.push_back(c);
        }
        return out;
    }

    // ---------------------------------------------------------------------------
    // chain-node rebuild: order a set of edges through their shared nodes
    // ---------------------------------------------------------------------------
    struct Chain
    {
        std::vector<osg::Vec3> pts;
        bool closed = false;
        int usag = 0;   // 1=exterior ring, 2=interior hole (0=unknown)
        int ornt = 0;   // orientation of the first oriented edge
    };

    // Signed area of a 2D ring (shoelace); positive = counter-clockwise.
    static double ringArea(const std::vector<osg::Vec3>& r)
    {
        double s = 0.0;
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
            s += (double)r[j].x() * r[i].y() - (double)r[i].x() * r[j].y();
        return s * 0.5;
    }

    // Is p inside a ring?  Ray casting; used to attach holes to their outer.
    static bool pointInRing(const osg::Vec2& p, const std::vector<osg::Vec3>& r)
    {
        bool inside = false;
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        {
            const osg::Vec3& a = r[i]; const osg::Vec3& b = r[j];
            if (((a.y() > p.y()) != (b.y() > p.y())) &&
                (p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()))
                inside = !inside;
        }
        return inside;
    }

    // Build a Vec3Array copy of a ring for osgVerse::Feature::addPoints().
    static osg::Vec3Array* toVec3Array(const std::vector<osg::Vec3>& pts)
    {
        osg::Vec3Array* va = new osg::Vec3Array;
        va->insert(va->end(), pts.begin(), pts.end());
        return va;
    }

    // Return false (and leave 'out' untouched) when the node has no geometry.
    // Returning (0,0,0) here used to inject the projection origin -- the image
    // centre -- into chains, producing the fan of long straight lines.
    static bool nodeXY(const std::vector<VecRec>& recs, const Projection& pr,
                       int nodeIdx, osg::Vec3& out)
    {
        if (nodeIdx >= 0 && nodeIdx < static_cast<int>(recs.size()) &&
            !recs[nodeIdx].pts.empty())
            { out = pr.toXY(recs[nodeIdx].pts[0]); return true; }
        return false;
    }

    // Append one edge's vertices to a chain, oriented startNode -> endNode.
    static void appendEdge(const std::vector<VecRec>& recs,
                           const Projection& pr, int eIdx, int fromNode, int toNode,
                           std::vector<osg::Vec3>& out)
    {
        const VecRec& e = recs[eIdx];
        if (e.pts.empty())
        {
            // straight edge: geometry comes from its two nodes, but only if
            // those nodes actually carry coordinates
            osg::Vec3 p;
            if (nodeXY(recs, pr, fromNode, p) && (out.empty() || out.back() != p))
                out.push_back(p);
            if (toNode != fromNode && nodeXY(recs, pr, toNode, p) &&
                (out.empty() || out.back() != p)) out.push_back(p);
            return;
        }

        bool forward = true;
        osg::Vec3 nf;
        bool haveFrom = nodeXY(recs, pr, fromNode, nf);
        if (haveFrom)
        {
            const S57::ChartPoint& f0 = e.pts.front();
            const S57::ChartPoint& f1 = e.pts.back();
            osg::Vec3 p0 = pr.toXY(f0), p1 = pr.toXY(f1);
            auto d2 = [](const osg::Vec3& a, const osg::Vec3& b) { return (a - b).length2(); };
            forward = d2(p0, nf) <= d2(p1, nf);
        }

        // S-57 requires SG2D's first/last points to equal the connected NODE
        // coordinates, so the endpoint nodes are already present.  Do NOT
        // prepend/append them again: that only duplicates ~3% of the vertices.
        if (forward)
        {
            for (const S57::ChartPoint& p : e.pts)
            {
                osg::Vec3 v = pr.toXY(p);
                if (out.empty() || out.back() != v) out.push_back(v);
            }
        }
        else
        {
            for (auto it = e.pts.rbegin(); it != e.pts.rend(); ++it)
            {
                osg::Vec3 v = pr.toXY(*it);
                if (out.empty() || out.back() != v) out.push_back(v);
            }
        }

    }

    static std::vector<Chain> buildChains(const ChartData& chart,
                                          const Projection& pr, const std::vector<int>& edgeIdx,
                                          const std::vector<int>* usagList = NULL,
                                          const std::vector<int>* orntList = NULL)
    {
        std::vector<Chain> result;
        const std::vector<VecRec>& recs = chart.recs;

        // node index -> edges incident at that node
        std::map<int, std::vector<int>> adj;
        std::vector<int> nodeA(edgeIdx.size(), -1), nodeB(edgeIdx.size(), -1);
        for (size_t k = 0; k < edgeIdx.size(); ++k)
        {
            const VecRec& e = recs[edgeIdx[k]]; int a = -1, b = -1;
            for (const SRef& r : e.links)
            {
                if (r.kind != 110 && r.kind != 120) continue;
                // O(log n) lookup through the chart spatial index instead of
                // scanning every record for each edge endpoint.
                int idx = chart.findSpatial(r.kind, r.rcid);
                if (idx < 0) continue;
                if (r.topi == 1) a = idx;
                else if (r.topi == 2) b = idx;
                else if (a < 0) a = idx;
                else if (b < 0) b = idx;
            }
            nodeA[k] = a; nodeB[k] = b;
            if (a >= 0) adj[a].push_back(static_cast<int>(k));
            if (b >= 0 && b != a) adj[b].push_back(static_cast<int>(k));
        }

        std::vector<bool> used(edgeIdx.size(), false);
        for (size_t s = 0; s < edgeIdx.size(); ++s)
        {
            if (used[s]) continue;
            int e0 = static_cast<int>(s);
            used[e0] = true;
            Chain chain;
            int startNode = nodeA[e0];
            if (startNode < 0) startNode = nodeB[e0];

            // prefer to begin at a degree-1 node (open polyline end)
            if (nodeA[e0] >= 0 && adj[nodeA[e0]].size() == 1 &&
                (nodeB[e0] < 0 || adj[nodeB[e0]].size() != 1))
                startNode = nodeA[e0];
            else if (nodeB[e0] >= 0 && adj[nodeB[e0]].size() == 1)
                startNode = nodeB[e0];

            int curNode = startNode, curEdge = e0;
            int guard = 0, limit = static_cast<int>(edgeIdx.size()) * 2 + 8;
            while (guard++ < limit)
            {
                int a = nodeA[curEdge], b = nodeB[curEdge], other = -1;
                if (a == curNode) other = b;
                else if (b == curNode) other = a;
                appendEdge(recs, pr, edgeIdx[curEdge], curNode, other, chain.pts);
                // remember USAG/ORNT of the first edge that carries one
                if (usagList && chain.usag == 0 &&
                    curEdge < static_cast<int>(usagList->size()) && (*usagList)[curEdge] != 0)
                    chain.usag = (*usagList)[curEdge];
                if (orntList && chain.ornt == 0 &&
                    curEdge < static_cast<int>(orntList->size()) && (*orntList)[curEdge] != 0)
                    chain.ornt = (*orntList)[curEdge];
                curNode = other;
                if (other >= 0 && other == startNode)
                {
                    chain.closed = true;
                    break;
                }

                // Only continue through a node when exactly one unused edge
                // remains.  At a topological branching node (degree > 2)
                // picking an arbitrary unused edge would splice unrelated
                // chains together; stop here and start a fresh chain instead.
                int nxt = -1;
                if (curNode >= 0)
                {
                    auto it = adj.find(curNode);
                    if (it != adj.end())
                    {
                        int count = 0, cand = -1;
                        for (int c : it->second)
                            if (!used[c]) { cand = c; ++count; }
                        if (count == 1) nxt = cand;
                    }
                }
                if (nxt < 0) break;   // open end / branch reached
                used[nxt] = true; curEdge = nxt;
            }

            if (!chain.pts.empty())
            {
                // drop the duplicated closing vertex that the topology may imply
                if (chain.pts.size() > 2 && chain.pts.front() == chain.pts.back())
                    chain.pts.pop_back();
                result.push_back(chain);
            }
        }
        return result;
    }

    // ---------------------------------------------------------------------------
    // colour helpers (kept on the Feature as user values so that readNode can
    // reproduce the per-object-class colours)
    // ---------------------------------------------------------------------------
    static void setFeatureColor(osgVerse::Feature* f, const osg::Vec4& c)
    {
        f->setUserValue("_ColorR", (double)c.r());
        f->setUserValue("_ColorG", (double)c.g());
        f->setUserValue("_ColorB", (double)c.b());
        f->setUserValue("_ColorA", (double)c.a());
    }

    static osg::Vec4 featureColor(osgVerse::Feature* f,
        const osg::Vec4& def = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f))
    {
        double r = def.r(), g = def.g(), b = def.b(), a = def.a();
        f->getUserValue("_ColorR", r); f->getUserValue("_ColorG", g);
        f->getUserValue("_ColorB", b); f->getUserValue("_ColorA", a);
        return osg::Vec4((float)r, (float)g, (float)b, (float)a);
    }

    // Parse every vector/feature record of one ISO8211 dataset (base cell or
    // update cell) into 'chart'.  Update cells carry no DSPM of their own, so
    // the caller passes the base cell's parameters (COMF/SOMF inheritance);
    // RUIN/RVER subfields are stored on the records for the update merge.
    static void parseDataset(const I8211::Iso8211Reader& rdr,
                             const S57::DatasetParameters& dspm, ChartData& chart,
                             bool isUpdate = false)
    {
        std::size_t n = rdr.recordCount();

        // ---- pass 1: vector records -------------------------------------------
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto& rec = rdr.record(i);
            if (!rec.find("VRID")) continue;

            bool ok = false;
            int kind = static_cast<int>(rdr.intSubfield(rec, "VRID", 0, "RCNM", 0, &ok));
            if (!ok || kind < 110 || kind > 140) continue;

            VecRec vr;
            vr.kind = kind;
            vr.rcid = rdr.intSubfield(rec, "VRID", 0, "RCID", 0, &ok);
            vr.ruin = static_cast<int>(rdr.intSubfield(rec, "VRID", 0, "RUIN", 0, &ok));
            vr.rver = static_cast<int>(rdr.intSubfield(rec, "VRID", 0, "RVER", 0, &ok));
            vr.pts = S57::spatialCoordinates(rdr, rec, dspm);
            vr.hasSg2d = rec.find("SG2D") != NULL;
            vr.hasSg3d = rec.find("SG3D") != NULL;
            vr.hasVrpt = rec.find("VRPT") != NULL;
            vr.sgcc = readControl(rdr, rec, "SGCC");
            vr.vrpc = readControl(rdr, rec, "VRPC");

            // VRPT pointer list (nodes for edges, edges for faces)
            if (rec.find("VRPT"))
            {
                const I8211::FieldDef* f = rec.find("VRPT");
                int reps = rdr.repeatCount(*f);
                for (int k = 0; k < reps; ++k)
                {
                    SRef r;
                    I8211::Value name = rdr.valueSubfield(rec, "VRPT", 0, "NAME", k);
                    if (!decodeName(name, r)) continue;
                    r.topi = static_cast<int>(rdr.intSubfield(rec, "VRPT", 0, "TOPI", k, &ok));
                    vr.links.push_back(r);
                }
            }

            chart.addVector(vr);
        }

        // ---- pass 2: feature records ------------------------------------------
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto& rec = rdr.record(i);
            if (!rec.find("FRID")) continue;

            FeatureRec fr;
            bool ok = false;
            fr.rcid = rdr.intSubfield(rec, "FRID", 0, "RCID", 0, &ok);
            fr.prim = static_cast<int>(rdr.intSubfield(rec, "FRID", 0, "PRIM", 0, &ok));
            fr.objl = static_cast<int>(rdr.intSubfield(rec, "FRID", 0, "OBJL", 0, &ok));
            fr.ruin = static_cast<int>(rdr.intSubfield(rec, "FRID", 0, "RUIN", 0, &ok));
            fr.rver = static_cast<int>(rdr.intSubfield(rec, "FRID", 0, "RVER", 0, &ok));
            fr.hasAttf = rec.find("ATTF") != NULL;
            fr.hasNatf = rec.find("NATF") != NULL;
            fr.attrs = S57::readAttributes(rdr, rec, dspm, isUpdate);
            fr.hasFspt = rec.find("FSPT") != NULL;
            fr.fspc = readControl(rdr, rec, "FSPC");
            fr.ffpc = readControl(rdr, rec, "FFPC");
            if (rec.find("FSPT"))
            {
                const I8211::FieldDef* f = rec.find("FSPT");
                int reps = rdr.repeatCount(*f);
                for (int k = 0; k < reps; ++k)
                {
                    SRef r;
                    I8211::Value name = rdr.valueSubfield(rec, "FSPT", 0, "NAME", k);
                    if (decodeName(name, r))
                    {
                        r.topi = static_cast<int>(rdr.intSubfield(rec, "FSPT", 0, "TOPI", k, &ok));
                        r.ornt = static_cast<int>(rdr.intSubfield(rec, "FSPT", 0, "ORNT", k, &ok));
                        r.usag = static_cast<int>(rdr.intSubfield(rec, "FSPT", 0, "USAG", k, &ok));
                        r.mask = static_cast<int>(rdr.intSubfield(rec, "FSPT", 0, "MASK", k, &ok));
                        fr.refs.push_back(r);
                    }
                }
            }
            chart.addFeature(fr);
        }
    }

    // Turn the (possibly update-merged) chart into a FeatureCollection.
    // 'degreesOut' selects the output CRS: false = local tangent plane
    // (metres, default), true = geographic WGS-84 degrees (EPSG:4326).
    static osgVerse::FeatureCollection* assembleChart(const ChartData& chart,
                                                      const S57::DatasetParameters& dspm,
                                                      bool degreesOut,
                                                      double displayScale = 0.0)
    {
        if (chart.features.empty()) return NULL;

        // ---- M_HOPA horizontal datum shift (HORDAT + SHIPAM) -----------------
        // S-57 Appendix A: SHIPAM = "latShift,lonShift" in minutes from the
        // specified horizontal datum (HORDAT) to the datum of the data.
        bool hopaFound = false, hopaValid = false;
        int hopaHordat = 2; double hopaLatMin = 0.0, hopaLonMin = 0.0;
        for (const FeatureRec& fr : chart.features)
        {
            if (fr.deleted || fr.objl != 304) continue;   // M_HOPA
            int hordat = 0; bool haveHordat = false;
            double latMin = 0.0, lonMin = 0.0; bool haveShipam = false;
            for (const S57::AttributeInstance& a : fr.attrs)
            {
                if (a.code == 400)
                {
                    double v = 0.0;
                    if (S57::attributeAsDouble(a.value, v)) { hordat = static_cast<int>(v); haveHordat = true; }
                }
                else if (a.code == 138)
                {
                    double la = 0.0, lo = 0.0;
                    if (std::sscanf(a.value.c_str(), "%lf , %lf", &la, &lo) == 2)
                        { latMin = la; lonMin = lo; haveShipam = true; }
                    else if (std::sscanf(a.value.c_str(), "%lf,%lf", &la, &lo) == 2)
                        { latMin = la; lonMin = lo; haveShipam = true; }
                }
            }
            if (haveShipam)
            {
                hopaFound = true; hopaValid = true;
                hopaHordat = haveHordat ? hordat : 2;
                hopaLatMin = latMin; hopaLonMin = lonMin;
                break;
            }
        }

        // ---- projection centre ------------------------------------------------
        Projection pr;
        if (chart.haveGeo) pr.set(chart.lonMin, chart.latMin, chart.lonMax, chart.latMax);
        pr.degreesOut = degreesOut;
        pr.datum = S57::molodenskyForHdat(dspm.hdat);
        int shiftMethod = 0;   // 0 = none, 1 = built-in Molodensky, 2 = M_HOPA SHIPAM
        if (hopaValid && hopaHordat == 2 && dspm.hdat != 2)
        {
            // SHIPAM already captures the WGS-84 <-> data datum offset; do not
            // apply a second (possibly conflicting) built-in datum shift.
            pr.datum.identity = true; pr.datum.known = true;
            pr.hopaShift = true;
            pr.hopaLatDeg = hopaLatMin / 60.0;
            pr.hopaLonDeg = hopaLonMin / 60.0;
            shiftMethod = 2;
        }
        else if (!pr.datum.identity && pr.datum.known)
            shiftMethod = 1;
        else if (hopaFound && hopaHordat != 2)
            OSG_WARN << "[ReaderWriterS57] M_HOPA specifies HORDAT=" << hopaHordat
                     << "; only WGS-84 (2) shift parameters are applied automatically"
                     << std::endl;
        if (!pr.datum.known)
            OSG_WARN << "[ReaderWriterS57] HDAT=" << dspm.hdat
                     << " is not in the built-in datum table (and no usable M_HOPA is "
                     << "parsed); leaving coordinates in the dataset datum"
                     << std::endl;

        osgVerse::FeatureCollection* collection = new osgVerse::FeatureCollection;
        // CRS metadata for downstream consumers
        collection->setUserValue("CRS", std::string(degreesOut ?
            "WGS84 (EPSG:4326, degrees)" : "LocalTangentPlane (metres)"));
        collection->setUserValue("HorizontalDatum", (double)dspm.hdat);
        if (chart.haveGeo)
        {
            collection->setUserValue("LonMin", chart.lonMin);
            collection->setUserValue("LonMax", chart.lonMax);
            collection->setUserValue("LatMin", chart.latMin);
            collection->setUserValue("LatMax", chart.latMax);
        }
        if (shiftMethod > 0)
        {
            collection->setUserValue("DatumShiftedToWGS84", 1.0);
            collection->setUserValue("DatumShiftMethod",
                std::string(shiftMethod == 2 ? "M_HOPA(SHIPAM)" : "Molodensky"));
        }
        for (const FeatureRec& fr : chart.features)
        {
            if (fr.deleted) continue;   // removed by an update cell
            // Optional SCAMIN display-scale filter (S-52 scale minimum):
            // feature is shown when displayScale <= SCAMIN.
            if (displayScale > 0.0)
            {
                bool skipByScamin = false;
                for (const S57::AttributeInstance& a : fr.attrs)
                {
                    if (a.code != 133) continue;   // SCAMIN
                    double scamin = 0.0;
                    if (S57::attributeAsDouble(a.value, scamin) &&
                        scamin > 0.0 && displayScale > scamin)
                        { skipByScamin = true; break; }
                }
                if (skipByScamin) continue;
            }
            S57::ObjectClassInfo oi = S57::objectClass(fr.objl);
            std::string acr = oi.valid ? oi.acronym : "UNK" + std::to_string(fr.objl);
            std::string cls = oi.valid ? oi.name : "(unknown object class)";
            std::string fname = acr + "_" + std::to_string(fr.rcid);

            // simple deterministic colour from the object class code
            static const osg::Vec4 palette[] = {
                {0.70f, 0.85f, 0.95f, 1.0f}, {0.95f, 0.75f, 0.55f, 1.0f},
                {0.75f, 0.90f, 0.70f, 1.0f}, {0.90f, 0.80f, 0.70f, 1.0f},
                {0.75f, 0.75f, 0.95f, 1.0f}, {0.95f, 0.90f, 0.60f, 1.0f},
                {0.80f, 0.70f, 0.90f, 1.0f}, {0.70f, 0.90f, 0.90f, 1.0f}
            };
            osg::Vec4 color = palette[(unsigned int)(fr.objl) %
                                      (sizeof(palette) / sizeof(palette[0]))];

            // resolve the referenced spatial records (USAG/ORNT stay parallel
            // to edgeRefs so that chain assembly can propagate them)
            std::vector<int> nodeRefs, edgeRefs, faceRefs, edgeUsags, edgeOrnts, edgeMasks;
            for (const SRef& r : fr.refs)
            {
                int idx = chart.findSpatial(r.kind, r.rcid);
                if (idx < 0) continue;
                if (r.kind == 110 || r.kind == 120) nodeRefs.push_back(idx);
                else if (r.kind == 130)
                {
                    edgeRefs.push_back(idx); edgeUsags.push_back(r.usag);
                    edgeOrnts.push_back(r.ornt); edgeMasks.push_back(r.mask);
                }
                else if (r.kind == 140) faceRefs.push_back(idx);
            }
            bool hasBoundaryMask = false;
            for (size_t k = 0; k < edgeRefs.size(); ++k)
                if (edgeMasks[k] == 1 || edgeUsags[k] == 3) hasBoundaryMask = true;

            // numeric attributes that carry the sounding/height units of the
            // cell (DUNI/HUNI): additionally exposed in metres as "<key>_m"
            static const char* k_depthAttrs[] = { "DRVAL1", "DRVAL2", "VALSOU" };
            static const char* k_heightAttrs[] = { "VERCLR", "VERLEN" };

            auto fillMeta = [&](osgVerse::Feature* ft)
            {
                ft->setName(fname);
                setFeatureColor(ft, color);
                ft->setUserValue("ObjectClass", cls);
                ft->setUserValue("ObjectAcronym", acr);
                ft->setUserValue("ObjectCode", (double)fr.objl);
                ft->setUserValue("RCID", (double)fr.rcid);
                ft->setUserValue("Primitive", (double)fr.prim);
                // metadata objects (M_QUAL/M_COVR/M_NPUB/M_NSYS ...) span the
                // whole cell and are presentation-only; flag them so raster
                // rendering can skip them (S-52 does not display metadata)
                if (acr.size() > 2 && acr[0] == 'M' && acr[1] == '_')
                    ft->setUserValue("IsMetaObject", 1.0);
                for (const S57::AttributeInstance& a : fr.attrs)
                {
                    S57::AttributeInfo ai = S57::attribute(static_cast<int>(a.code));
                    std::string key = ai.valid ? ai.acronym : "A" + std::to_string(a.code);
                    if (key.empty()) continue;

                    double dv = 0.0;
                    bool numeric = S57::attributeAsDouble(a.value, dv);
                    if (ai.valid && ai.type == S57::AttrValueType::Text)
                        numeric = false;   // catalogue says this is a string
                    if (numeric)
                        ft->setUserValue(key, dv);                    // typed number
                    else if (!a.value.empty())
                        ft->setUserValue(key, a.value);               // text

                    // Human-readable names for enumerated/list attributes
                    if (ai.valid && (ai.type == S57::AttrValueType::Enum ||
                                     ai.type == S57::AttrValueType::List))
                    {
                        std::string joined;
                        const char* p = a.value.c_str();
                        while (*p)
                        {
                            while (*p == ' ' || *p == ',' || *p == '/') ++p;
                            if (!*p) break;
                            char* end = NULL;
                            long code = std::strtol(p, &end, 10);
                            if (end == p) { ++p; continue; }
                            std::string vn = S57::attributeValueName(
                                static_cast<int>(a.code), static_cast<int>(code));
                            if (!joined.empty()) joined += ", ";
                            joined += vn.empty() ? std::string(p, end - p) : vn;
                            p = end;
                        }
                        if (!joined.empty())
                            ft->setUserValue(key + "_Name", joined);
                    }

                    if (dv != 0.0 || a.value == "0")
                    {
                        for (const char* d : k_depthAttrs)
                            if (key == d)
                                { ft->setUserValue(key + "_m", dv * dspm.depthUnitMetres()); break; }
                        for (const char* h : k_heightAttrs)
                            if (key == h)
                                { ft->setUserValue(key + "_m", dv * dspm.heightUnitMetres()); break; }
                    }
                }
            };

            bool made = false;
            if (fr.prim == 1)   // ---------------- point ----------------
            {
                osgVerse::Feature* feature = new osgVerse::Feature;
                fillMeta(feature); feature->setType(GL_POINTS);

                for (int idx : nodeRefs)
                {
                    const VecRec& v = chart.recs[idx];
                    if (v.pts.empty()) continue;
                    // A SOUNDG isolated node carries a whole row of SG3D
                    // points ("multi-point soundings"), each with its own
                    // VE3D depth -- add every point, not just the first.
                    int depthCount = 0;
                    double dmin = 1e30, dmax = -1e30;
                    for (const S57::ChartPoint& p3 : v.pts)
                    {
                        osg::Vec3 p = pr.toXY(p3);
                        if (p3.hasDepth)
                        {
                            // S-57 stores positive depths below the sounding
                            // datum, so the 3D Z is negative (down).
                            double depthM = p3.depth * dspm.depthUnitMetres();
                            p.z() = static_cast<float>(-depthM);
                            depthCount++;
                            if (depthM < dmin) dmin = depthM;
                            if (depthM > dmax) dmax = depthM;
                        }
                        feature->addPoint(p);
                        made = true;
                    }
                    if (depthCount > 0)
                    {
                        feature->setUserValue("HasDepth", (double)depthCount);
                        if (depthCount == 1)
                            feature->setUserValue("Depth_m", dmax);
                        else
                        {
                            feature->setUserValue("DepthMin_m", dmin);
                            feature->setUserValue("DepthMax_m", dmax);
                        }
                    }
                }
                for (int idx : edgeRefs)  // fallback: edge-vertex point objects
                {
                    const VecRec& v = chart.recs[idx];
                    if (!v.pts.empty())
                        { feature->addPoint(pr.toXY(v.pts[0])); made = true; }
                }
                if (made) collection->push_back(feature);
            }
            else if (fr.prim == 2)  // ---------------- line ----------------
            {
                std::vector<int> ids = edgeRefs;
                if (ids.empty() && !faceRefs.empty())
                {
                    for (int fi : faceRefs)
                        for (const SRef& l : chart.recs[fi].links)
                            if (l.kind == 130)
                            {
                                int ei = chart.findSpatial(130, l.rcid);
                                if (ei >= 0)
                                {
                                    ids.push_back(ei);
                                    edgeUsags.push_back(0); edgeOrnts.push_back(0);
                                    edgeMasks.push_back(0);
                                }
                            }
                }

                // S-52 8.6.2: masked edges (MASK=1) and edges truncated by
                // the data limit (USAG=3) are not drawn.
                std::vector<int> drawIds, drawUsags, drawOrnts;
                for (size_t k = 0; k < ids.size(); ++k)
                {
                    if (edgeMasks[k] == 1 || edgeUsags[k] == 3) continue;
                    drawIds.push_back(ids[k]);
                    drawUsags.push_back(edgeUsags[k]);
                    drawOrnts.push_back(edgeOrnts[k]);
                }
                std::vector<Chain> chains = hasBoundaryMask
                    ? buildChains(chart, pr, drawIds, &drawUsags, &drawOrnts)
                    : buildChains(chart, pr, ids, &edgeUsags, &edgeOrnts);
                for (const Chain& c : chains)
                {
                    if (c.pts.size() < 2) continue;
                    osgVerse::Feature* cf = new osgVerse::Feature;   // one feature per chain
                    fillMeta(cf); cf->setType(c.closed ? GL_LINE_LOOP : GL_LINE_STRIP);

                    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
                    va->insert(va->end(), c.pts.begin(), c.pts.end());
                    cf->addPoints(va.get()); collection->push_back(cf);
                }
            }
            else  // prim == 3 (area) or coverage
            {
                std::vector<int> ids = edgeRefs;
                if (ids.empty() && !faceRefs.empty())
                {
                    for (int fi : faceRefs)
                        for (const SRef& l : chart.recs[fi].links)
                            if (l.kind == 130)
                            {
                                int ei = chart.findSpatial(130, l.rcid);
                                if (ei >= 0)
                                {
                                    ids.push_back(ei);
                                    edgeUsags.push_back(0); edgeOrnts.push_back(0);
                                    edgeMasks.push_back(0);
                                }
                            }
                }

                // Area FILL uses complete rings including masked/truncated
                // edges; those flags only control what boundary is stroked.
                std::vector<Chain> rings = buildChains(chart, pr, ids, &edgeUsags, &edgeOrnts);
                if (!rings.empty())
                {
                    struct RingData
                    {
                        std::vector<osg::Vec3> pts;
                        double area = 0.0;
                        int usag = 0;        // FSPT.USAG: 1=exterior, 2=hole
                        int depth = 0;       // how many other rings contain this one
                        bool hole = false;   // interior ring (hole)
                    };
                    std::vector<RingData> closed;

                    for (const Chain& r : rings)
                    {
                        if (!r.closed) continue;          // truncated by the cell edge
                        if (r.pts.size() < 3) continue;   // degenerate leftover ring
                        RingData rd; rd.pts = r.pts; rd.usag = r.usag;
                        if (rd.pts.size() > 2 && rd.pts.front() == rd.pts.back()) rd.pts.pop_back();
                        if (rd.pts.size() < 3) continue;  // degenerate after dedup
                        rd.area = ringArea(rd.pts); closed.push_back(rd);
                    }

                    // nesting depth: an even depth is an exterior, odd a hole.
                    // FSPT.USAG overrides the geometric guess when present.
                    for (size_t i = 0; i < closed.size(); ++i)
                    {
                        const osg::Vec3& p = closed[i].pts[0];
                        for (size_t j = 0; j < closed.size(); ++j)
                        {
                            if (i == j) continue;
                            if (pointInRing(osg::Vec2(p.x(), p.y()), closed[j].pts)) closed[i].depth++;
                        }
                        bool hole = (closed[i].depth % 2 == 1);
                        if (closed[i].usag == 1) hole = false;
                        else if (closed[i].usag == 2) hole = true;
                        closed[i].hole = hole;
                    }

                    // attach each hole to the smallest exterior containing it,
                    // then emit ONE feature per exterior: [outer, hole, hole...].
                    // Mixing all rings of a cell into a single polygon (old code)
                    // makes odd/even-odd fill draw spurious long triangles.
                    std::vector<std::vector<size_t>> owned(closed.size());
                    for (size_t h = 0; h < closed.size(); ++h)
                    {
                        if (!closed[h].hole) continue;
                        const osg::Vec3& p = closed[h].pts[0];
                        int best = -1; double bestArea = 1e300;
                        for (size_t o = 0; o < closed.size(); ++o)
                        {
                            if (closed[o].hole || o == h) continue;
                            if (!pointInRing(osg::Vec2(p.x(), p.y()), closed[o].pts)) continue;
                            if (fabs(closed[o].area) < bestArea)
                                { bestArea = fabs(closed[o].area); best = static_cast<int>(o); }
                        }
                        if (best >= 0) owned[best].push_back(h);
                        else closed[h].hole = false;   // orphan hole: keep as exterior
                    }

                    for (size_t o = 0; o < closed.size(); ++o)
                    {
                        if (closed[o].hole) continue;
                        osgVerse::Feature* area = new osgVerse::Feature;
                        fillMeta(area); area->setType(GL_POLYGON);
                        area->addPoints(toVec3Array(closed[o].pts));
                        for (size_t h : owned[o]) area->addPoints(toVec3Array(closed[h].pts));
                        area->setUserValue("ExteriorRings", 1.0);
                        area->setUserValue("InteriorRings", (double)owned[o].size());
                        if (hasBoundaryMask)
                            area->setUserValue("_BoundarySeparate", 1.0);
                        collection->push_back(area);
                    }

                    // When some edges are masked or lie on the data limit,
                    // stroke only the drawable boundary segments (S-52
                    // 8.6.2).  Reuse the node-based chain builder on the
                    // filtered edge set so straight edges and orientation
                    // issues are handled consistently with line features.
                    if (hasBoundaryMask)
                    {
                        std::vector<int> drawIds, drawUsags, drawOrnts;
                        for (size_t k = 0; k < edgeRefs.size(); ++k)
                        {
                            if (edgeMasks[k] == 1 || edgeUsags[k] == 3) continue;
                            drawIds.push_back(edgeRefs[k]);
                            drawUsags.push_back(edgeUsags[k]);
                            drawOrnts.push_back(edgeOrnts[k]);
                        }
                        std::vector<Chain> boundary =
                            buildChains(chart, pr, drawIds, &drawUsags, &drawOrnts);
                        for (const Chain& c : boundary)
                        {
                            if (c.pts.size() < 2) continue;
                            osgVerse::Feature* bf = new osgVerse::Feature;
                            fillMeta(bf);
                            bf->setType(c.closed ? GL_LINE_LOOP : GL_LINE_STRIP);
                            bf->addPoints(toVec3Array(c.pts));
                            bf->setUserValue("IsAreaBoundary", 1.0);
                            collection->push_back(bf);
                        }
                    }

                    // rings truncated by the cell boundary: boundary-only loops
                    for (const Chain& r : rings)
                    {
                        if (r.closed || r.pts.size() < 3) continue;
                        // Data-limit/truncated boundaries are not stroked when
                        // mask flags are present (handled above).
                        if (hasBoundaryMask) continue;
                        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
                        va->insert(va->end(), r.pts.begin(), r.pts.end());
                        if (va->size() > 2 && (*va)[0] == (*va)[va->size() - 1]) va->pop_back();

                        osgVerse::Feature* feature = new osgVerse::Feature;
                        // truncated chains are OPEN: a LINE_LOOP would draw a
                        // spurious long segment from the last point to the first
                        fillMeta(feature); feature->setType(GL_LINE_STRIP);
                        feature->addPoints(va.get()); collection->push_back(feature);
                    }
                }
            }
        }
        return collection;
    }

    // ---------------------------------------------------------------------------
    // S-101 (S-100 Part 10a) -> FeatureCollection
    // ---------------------------------------------------------------------------
    static std::string s101ClassToS57(const std::string& cls)
    {
        static const struct { const char* s101; const char* s57; } map[] = {
            { "DepthArea", "DEPARE" }, { "DepthContour", "DEPCNT" },
            { "Sounding", "SOUNDG" }, { "SeabedArea", "SEAARE" },
            { "LandArea", "LNDARE" }, { "Coastline", "COALNE" },
            { "ShorelineConstruction", "SLCONS" }, { "DredgedArea", "DRGARE" },
            { "DumpingGround", "DMPGRD" }, { "Obstruction", "OBSTRN" },
            { "Wreck", "WRECKS" }, { "UnderwaterAwashRock", "UWTROC" },
            { "UnderwaterRock", "UWTROC" }, { "DataCoverage", "M_COVR" },
            { "NavigationalSystemOfMarks", "M_NSYS" }, { "QualityOfData", "M_QUAL" },
            { "BuiltUpArea", "BUAARE" }, { "AnchorageArea", "ACHARE" },
            { "Fairway", "FAIRWY" }, { "RestrictedArea", "RESARE" },
            { "CautionArea", "CTNARE" }, { "PilotBoardingPlace", "PILBOP" },
            { "MagneticVariation", "MAGVAR" }, { "TidalStreamFloodEbb", "TS_FEB" },
            { "RadarTransponderBeacon", "RTPBCN" }, { "Landmark", "LNDMRK" },
            { "LateralBuoy", "BOYLAT" }, { "CardinalBuoy", "BOYCAR" },
            { "IsolatedDangerBuoy", "BOYISD" }, { "SafeWaterBuoy", "BOYSAW" },
            { "SpecialPurposeBuoy", "BOYSPP" }, { "LateralBeacon", "BCNLAT" },
            { "CardinalBeacon", "BCNCAR" }, { "IsolatedDangerBeacon", "BCNISD" },
            { "SafeWaterBeacon", "BCNSAW" }, { "SpecialPurposeBeacon", "BCNSPP" },
            { "Berth", "BERTHS" }, { "DistanceMark", "DISMAR" },
            { "FoulArea", "FOULAR" }, { "CableArea", "CBLARE" },
            { "PipelineArea", "PIPARE" }, { "Bridge", "BRIDGE" },
            { "Canal", "CANALS" }, { "CanalBank", "CANBNK" },
            { "Road", "ROADWY" }, { "Runway", "RUNWAY" },
            { "Lighthouse", "LNDMRK" }, { "Topmark", "TOPMAR" },
            { "RadioCallingInPoint", "COMARE" }, { "BuoySpecialPurpose", "BOYSPP" },
            { "LightAllAround", "LIGHTS" }, { "LightSectored", "LIGHTS" },
        };
        for (const auto& e : map)
            if (cls == e.s101) return e.s57;
        if (cls.compare(0, 5, "Light") == 0) return "LIGHTS";
        return cls;
    }

    static std::string s101AttrAlias(const std::string& name)
    {
        static const struct { const char* s101; const char* s57; } map[] = {
            { "scaleMinimum", "SCAMIN" },
            { "depthRangeMinimumValue", "DRVAL1" },
            { "depthRangeMaximumValue", "DRVAL2" },
            { "valueOfSounding", "VALSOU" },
            { "valueOfDepthContour", "VALDCO" },
            { "valueOfNominalRange", "VALNMR" },
            { "colour", "COLOUR" },
            { "featureName.name", "OBJNAM" },
            { "information.text", "INFORM" },
            { "verticalClearance", "VERCLR" },
            { "height", "HEIGHT" },
            { "scaleMaximum", "SCAMAX" },
            { "text", "INFORM" },
        };
        for (const auto& e : map)
            if (name == e.s101) return e.s57;
        return name;
    }

    static osgVerse::FeatureCollection* assembleS101Chart(
        const osgS101::Dataset& ds, bool degreesOut, double displayScale = 0.0)
    {
        if (!ds.loaded || ds.features.empty()) return NULL;

        Projection pr;
        if (ds.haveGeo) pr.set(ds.lonMin, ds.latMin, ds.lonMax, ds.latMax);
        pr.degreesOut = degreesOut;
        pr.datum.identity = true; pr.datum.known = true;   // S-101 coordinates are WGS-84

        osgVerse::FeatureCollection* collection = new osgVerse::FeatureCollection;
        collection->setUserValue("CRS", std::string(degreesOut ?
            "WGS84 (EPSG:4326, degrees)" : "LocalTangentPlane (metres)"));
        collection->setUserValue("HorizontalDatum", 2.0);
        collection->setUserValue("S101", 1.0);
        collection->setUserValue("ProductSpec", ds.productSpec);
        collection->setUserValue("DatasetName", ds.name);
        collection->setUserValue("Edition", ds.edition);
        if (ds.haveGeo)
        {
            collection->setUserValue("LonMin", ds.lonMin);
            collection->setUserValue("LonMax", ds.lonMax);
            collection->setUserValue("LatMin", ds.latMin);
            collection->setUserValue("LatMax", ds.latMax);
        }

        static const osg::Vec4 palette[] = {
            {0.70f, 0.85f, 0.95f, 1.0f}, {0.95f, 0.75f, 0.55f, 1.0f},
            {0.75f, 0.90f, 0.70f, 1.0f}, {0.90f, 0.80f, 0.70f, 1.0f},
            {0.75f, 0.75f, 0.95f, 1.0f}, {0.95f, 0.90f, 0.60f, 1.0f},
            {0.80f, 0.70f, 0.90f, 1.0f}, {0.70f, 0.90f, 0.90f, 1.0f}
        };

        for (const osgS101::FeatureRec& fr : ds.features)
        {
            if (fr.ruin == 2) continue;

            // Flatten nested attributes using PAIX (1-based parent index in ATTR).
            std::vector<std::pair<std::string, std::string> > flat;
            flat.reserve(fr.attrs.size());
            for (std::size_t ai = 0; ai < fr.attrs.size(); ++ai)
            {
                const osgS101::Attribute& a = fr.attrs[ai];
                std::vector<std::string> chain;
                int p = a.paix; int guard = 0;
                while (p > 0 && p <= static_cast<int>(fr.attrs.size()) && guard++ < 16)
                {
                    const osgS101::Attribute& par = fr.attrs[p - 1];
                    chain.push_back(par.name);
                    p = par.paix;
                }
                std::reverse(chain.begin(), chain.end());
                std::string name;
                for (const std::string& c : chain) name += c + ".";
                name += a.name;
                if (!a.value.empty()) flat.push_back(std::make_pair(name, a.value));
            }

            // Optional SCAMIN filtering: S-101 scaleMinimum is the counterpart.
            if (displayScale > 0.0)
            {
                bool skip = false;
                for (const auto& kv : flat)
                {
                    if (kv.first != "scaleMinimum") continue;
                    double scamin = 0.0;
                    if (S57::attributeAsDouble(kv.second, scamin) &&
                        scamin > 0.0 && displayScale > scamin) { skip = true; break; }
                }
                if (skip) continue;
            }

            std::string s57acr = s101ClassToS57(fr.className);
            osg::Vec4 color = palette[static_cast<unsigned int>(fr.nftc) % 8];
            bool isMeta = (s57acr.size() > 2 && s57acr[0] == 'M' && s57acr[1] == '_');

            auto fillMeta = [&](osgVerse::Feature* ft, int prim)
            {
                ft->setName(s57acr + "_" + std::to_string(fr.rcid));
                setFeatureColor(ft, color);
                ft->setUserValue("ObjectClass", fr.className);
                ft->setUserValue("ObjectAcronym", s57acr);
                ft->setUserValue("ObjectCode", (double)fr.nftc);
                ft->setUserValue("RCID", (double)fr.rcid);
                ft->setUserValue("Primitive", (double)prim);
                ft->setUserValue("S101Class", fr.className);
                if (isMeta) ft->setUserValue("IsMetaObject", 1.0);
                for (const auto& kv : flat)
                {
                    std::string alias = s101AttrAlias(kv.first);
                    double dv = 0.0;
                    bool numeric = S57::attributeAsDouble(kv.second, dv);
                    if (numeric)
                    {
                        ft->setUserValue(kv.first, dv);
                        if (alias != kv.first) ft->setUserValue(alias, dv);
                        if (alias == "DRVAL1" || alias == "DRVAL2" || alias == "VALSOU" ||
                            alias == "VALDCO" || alias == "VERCLR" || alias == "HEIGHT")
                        {
                            ft->setUserValue(alias + "_m", dv);
                            if (kv.first != alias) ft->setUserValue(kv.first + "_m", dv);
                        }
                    }
                    else
                    {
                        ft->setUserValue(kv.first, kv.second);
                        if (alias != kv.first) ft->setUserValue(alias, kv.second);
                    }
                }
            };

            std::vector<const osgS101::SpatialRef*> pointRefs, multiRefs, lineRefs, surfRefs;
            for (const osgS101::SpatialRef& sp : fr.spas)
            {
                switch (sp.kind)
                {
                    case 110: pointRefs.push_back(&sp); break;
                    case 115: multiRefs.push_back(&sp); break;
                    case 120: case 125: lineRefs.push_back(&sp); break;
                    case 130: surfRefs.push_back(&sp); break;
                    default: break;
                }
            }
            if (fr.spas.empty()) continue;
            int prim = !surfRefs.empty() ? 3 : (!lineRefs.empty() ? 2 : 1);

            // ---- points (110) ------------------------------------------------
            if (!pointRefs.empty())
            {
                osgVerse::Feature* pf = new osgVerse::Feature;
                fillMeta(pf, prim); pf->setType(GL_POINTS);
                bool made = false;
                for (const osgS101::SpatialRef* sp : pointRefs)
                {
                    std::map<unsigned int, osgS101::PointRec>::const_iterator it =
                        ds.points.find(sp->rcid);
                    if (it == ds.points.end()) continue;
                    const osgS101::Point& p = it->second.pt;
                    pf->addPoint(pr.toXY(S57::ChartPoint{ p.lon, p.lat, 0.0, false, true }));
                    made = true;
                }
                if (made) collection->push_back(pf); else pf->unref();
            }

            // ---- multipoints / soundings (115) -------------------------------
            if (!multiRefs.empty())
            {
                osgVerse::Feature* pf = new osgVerse::Feature;
                fillMeta(pf, prim); pf->setType(GL_POINTS);
                bool made = false; int depthCount = 0;
                double dmin = 1e30, dmax = -1e30;
                for (const osgS101::SpatialRef* sp : multiRefs)
                {
                    std::map<unsigned int, osgS101::MultiRec>::const_iterator it =
                        ds.multis.find(sp->rcid);
                    if (it == ds.multis.end()) continue;
                    for (const osgS101::Point& p : it->second.points)
                    {
                        S57::ChartPoint cp; cp.lon = p.lon; cp.lat = p.lat; cp.valid = true;
                        osg::Vec3 v = pr.toXY(cp);
                        double depthM = p.depth;   // S-101 ZCOO: positive below datum
                        if (p.hasDepth)
                        {
                            v.z() = static_cast<float>(-depthM);
                            depthCount++;
                            if (depthM < dmin) dmin = depthM;
                            if (depthM > dmax) dmax = depthM;
                        }
                        pf->addPoint(v); made = true;
                    }
                }
                if (depthCount > 0)
                {
                    pf->setUserValue("HasDepth", (double)depthCount);
                    if (depthCount == 1) pf->setUserValue("Depth_m", dmax);
                    else { pf->setUserValue("DepthMin_m", dmin); pf->setUserValue("DepthMax_m", dmax); }
                }
                if (made) collection->push_back(pf); else pf->unref();
            }

            // ---- lines (curves 120 / composite curves 125) -------------------
            if (!lineRefs.empty())
            {
                std::vector<osg::Vec3> chain;
                auto flushLine = [&]()
                {
                    if (chain.size() >= 2)
                    {
                        osgVerse::Feature* cf = new osgVerse::Feature;
                        fillMeta(cf, prim); cf->setType(GL_LINE_STRIP);
                        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
                        va->insert(va->end(), chain.begin(), chain.end());
                        cf->addPoints(va.get()); collection->push_back(cf);
                    }
                    chain.clear();
                };
                auto samePt = [](const osg::Vec3& a, const osg::Vec3& b)
                { osg::Vec3 d = a - b; return d.length2() < 1e-4f; };

                for (const osgS101::SpatialRef* sp : lineRefs)
                {
                    if (sp->mask == 1) continue;   // masked edge not stroked
                    std::vector<osgS101::Point> pts;
                    if (sp->kind == 120)
                    {
                        std::map<unsigned int, osgS101::CurveRec>::const_iterator it =
                            ds.curves.find(sp->rcid);
                        if (it == ds.curves.end()) continue;
                        pts = osgS101::curvePoints(ds, it->second);
                        if (sp->ornt == 2) std::reverse(pts.begin(), pts.end());
                    }
                    else
                    {
                        std::map<unsigned int, osgS101::CompositeRec>::const_iterator it =
                            ds.composites.find(sp->rcid);
                        if (it == ds.composites.end()) continue;
                        pts = osgS101::compositePoints(ds, it->second, sp->ornt);
                    }
                    if (pts.empty()) continue;
                    std::vector<osg::Vec3> seg;
                    for (const osgS101::Point& p : pts)
                    {
                        S57::ChartPoint cp; cp.lon = p.lon; cp.lat = p.lat; cp.valid = true;
                        seg.push_back(pr.toXY(cp));
                    }
                    if (chain.empty()) chain = seg;
                    else if (samePt(chain.back(), seg.front()))
                        chain.insert(chain.end(), seg.begin() + 1, seg.end());
                    else if (samePt(chain.back(), seg.back()))
                        chain.insert(chain.end(), seg.rbegin() + 1, seg.rend());
                    else { flushLine(); chain = seg; }
                }
                flushLine();
            }

            // ---- areas (surfaces 130) ---------------------------------------
            if (!surfRefs.empty())
            {
                struct S101Ring
                {
                    std::vector<osg::Vec3> pts;
                    double area = 0.0;
                    int usag = 1, depth = 0;
                    bool hole = false;
                };
                std::vector<S101Ring> closed;
                std::vector<osgS101::Ring> open;

                for (const osgS101::SpatialRef* sp : surfRefs)
                {
                    std::map<unsigned int, osgS101::SurfaceRec>::const_iterator it =
                        ds.surfaces.find(sp->rcid);
                    if (it == ds.surfaces.end()) continue;
                    std::vector<osgS101::Ring> rings = osgS101::surfaceRings(ds, it->second);
                    for (const osgS101::Ring& rr : rings)
                    {
                        if (!rr.closed || rr.pts.size() < 3)
                        {
                            if (rr.usag != 3) open.push_back(rr);   // data-limit ring not drawn
                            continue;
                        }
                        S101Ring rd; rd.usag = rr.usag;
                        for (const osgS101::Point& p : rr.pts)
                        {
                            S57::ChartPoint cp; cp.lon = p.lon; cp.lat = p.lat; cp.valid = true;
                            rd.pts.push_back(pr.toXY(cp));
                        }
                        if (rd.pts.size() > 2 && rd.pts.front() == rd.pts.back()) rd.pts.pop_back();
                        if (rd.pts.size() < 3) continue;
                        rd.area = ringArea(rd.pts);
                        closed.push_back(rd);
                    }
                }

                for (std::size_t i = 0; i < closed.size(); ++i)
                {
                    const osg::Vec3& p = closed[i].pts[0];
                    for (std::size_t j = 0; j < closed.size(); ++j)
                    {
                        if (i == j) continue;
                        if (pointInRing(osg::Vec2(p.x(), p.y()), closed[j].pts)) closed[i].depth++;
                    }
                    bool hole = (closed[i].depth % 2 == 1);
                    if (closed[i].usag == 1 || closed[i].usag == 3) hole = false;
                    else if (closed[i].usag == 2) hole = true;
                    closed[i].hole = hole;
                }
                std::vector<std::vector<std::size_t> > owned(closed.size());
                for (std::size_t h = 0; h < closed.size(); ++h)
                {
                    if (!closed[h].hole) continue;
                    const osg::Vec3& p = closed[h].pts[0];
                    int best = -1; double bestArea = 1e300;
                    for (std::size_t o = 0; o < closed.size(); ++o)
                    {
                        if (closed[o].hole || o == h) continue;
                        if (!pointInRing(osg::Vec2(p.x(), p.y()), closed[o].pts)) continue;
                        if (fabs(closed[o].area) < bestArea)
                        { bestArea = fabs(closed[o].area); best = static_cast<int>(o); }
                    }
                    if (best >= 0) owned[best].push_back(h);
                    else closed[h].hole = false;
                }
                for (std::size_t o = 0; o < closed.size(); ++o)
                {
                    if (closed[o].hole) continue;
                    osgVerse::Feature* area = new osgVerse::Feature;
                    fillMeta(area, prim); area->setType(GL_POLYGON);
                    area->addPoints(toVec3Array(closed[o].pts));
                    for (std::size_t h : owned[o]) area->addPoints(toVec3Array(closed[h].pts));
                    area->setUserValue("ExteriorRings", 1.0);
                    area->setUserValue("InteriorRings", (double)owned[o].size());
                    collection->push_back(area);
                }
                for (const osgS101::Ring& rr : open)
                {
                    osgVerse::Feature* lf = new osgVerse::Feature;
                    fillMeta(lf, prim); lf->setType(GL_LINE_STRIP);
                    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
                    for (const osgS101::Point& p : rr.pts)
                    {
                        S57::ChartPoint cp; cp.lon = p.lon; cp.lat = p.lat; cp.valid = true;
                        va->push_back(pr.toXY(cp));
                    }
                    lf->addPoints(va.get()); collection->push_back(lf);
                }
            }
        }
        return collection;
    }

    // ---------------------------------------------------------------------------
    // P1: update cells (.001 .002 ...).  Per S-57 Appendix 2 an update record
    // carries a RUIN subfield in its VRID/FRID field:
    //     1 = insert (new record), 2 = delete (key-only record), 3 = modify
    // and its RVER must be exactly one higher than the version it replaces.
    // A cell can be cancelled by an update whose DSID.EDTN starts with '0'.
    // ---------------------------------------------------------------------------
    struct UpdateStats
    {
        std::string file;
        int inserts = 0, deletes = 0, modifies = 0, skipped = 0;
        bool cancelled = false;
    };

    static bool rverChainOk(int baseRver, int updRver, const char* what,
                            long long rcid, const std::string& file)
    {
        if (baseRver > 0 && updRver > 0 && updRver != baseRver + 1)
        {
            OSG_WARN << "[ReaderWriterS57] broken RVER chain in "
                     << osgDB::getSimpleFileName(file) << ": " << what
                     << " RCID " << rcid << " expects RVER " << (baseRver + 1)
                     << ", got " << updRver << " (record skipped)" << std::endl;
            return false;
        }
        return true;
    }

    // Apply one update control list (SGCC/VRPC/FSPC) to an existing list.
    // UI: 1=insert before IX, 2=delete, 3=modify (replace in place); IX is
    // 1-based and 0 means 1.  Incoming items are consumed in order.
    template <typename T>
    static std::vector<T> applyControl(const std::vector<T>& existing,
                                       const std::vector<T>& incoming,
                                       const std::vector<UpdateCtl>& ctl)
    {
        std::vector<T> out = existing;
        std::size_t ui = 0;
        for (const UpdateCtl& c : ctl)
        {
            std::size_t idx = (c.ix > 0) ? static_cast<std::size_t>(c.ix - 1) : 0;
            std::size_t nc = (c.nc > 0) ? static_cast<std::size_t>(c.nc) : 0;
            if (c.ui == 1)                     // insert nc items before idx
            {
                std::size_t avail = (ui < incoming.size()) ? incoming.size() - ui : 0;
                std::size_t take = std::min(nc, avail);
                if (idx > out.size()) idx = out.size();
                out.insert(out.begin() + idx, incoming.begin() + ui,
                           incoming.begin() + ui + take);
                ui += take;
            }
            else if (c.ui == 2)                // delete nc items at idx
            {
                if (idx < out.size())
                {
                    std::size_t e = std::min(idx + nc, out.size());
                    out.erase(out.begin() + idx, out.begin() + e);
                }
            }
            else if (c.ui == 3)                // modify nc items in place
            {
                std::size_t avail = (ui < incoming.size()) ? incoming.size() - ui : 0;
                std::size_t take = std::min(nc, avail);
                for (std::size_t k = 0; k < take && idx + k < out.size(); ++k)
                    out[idx + k] = incoming[ui + k];
                ui += take;
            }
        }
        return out;
    }

    // S-57 8.4.2.1: an update MODIFY carries only changed attributes.  A code
    // replaces the base value; a DEL (0x7F) value removes the attribute; all
    // other base attributes survive.
    static void mergeAttributeDelta(std::vector<S57::AttributeInstance>& base,
                                    const std::vector<S57::AttributeInstance>& delta)
    {
        for (const S57::AttributeInstance& d : delta)
        {
            for (std::vector<S57::AttributeInstance>::iterator it = base.begin();
                 it != base.end(); )
            {
                if (it->code == d.code) it = base.erase(it);
                else ++it;
            }
        }
        for (const S57::AttributeInstance& d : delta)
        {
            if (!d.isDelete) base.push_back(d);
        }
    }

    static std::vector<S57::AttributeInstance> withoutDeletes(
        const std::vector<S57::AttributeInstance>& in)
    {
        std::vector<S57::AttributeInstance> out;
        for (const S57::AttributeInstance& a : in)
            if (!a.isDelete) out.push_back(a);
        return out;
    }

    // An update cell is its own data set and may carry DSSI/DSPM (COMF/SOMF
    // and text lexical levels).  Fall back to the base cell when absent.
    static S57::DatasetParameters updateParameters(
        const I8211::Iso8211Reader& rdr, const S57::DatasetParameters& base)
    {
        S57::DatasetParameters p = base;
        for (std::size_t i = 0; i < rdr.recordCount(); ++i)
        {
            const I8211::RecordDef& rec = rdr.record(i);
            if (rec.find("DSSI")) S57::readDssi(rdr, rec, p);
            if (rec.find("DSPM"))
            {
                S57::DatasetParameters up = S57::readDspm(rdr, rec);
                if (up.present)
                {
                    if (up.hdat > 0) p.hdat = up.hdat;
                    if (up.vdat > 0) p.vdat = up.vdat;
                    if (up.sdat > 0) p.sdat = up.sdat;
                    if (up.cscl > 0) p.cscl = up.cscl;
                    if (up.duni > 0) p.duni = up.duni;
                    if (up.huni > 0) p.huni = up.huni;
                    if (up.puni > 0) p.puni = up.puni;
                    if (up.coun > 0) p.coun = up.coun;
                    if (up.comf > 0) p.comf = up.comf;
                    if (up.somf > 0) p.somf = up.somf;
                    if (!up.comt.empty()) p.comt = up.comt;
                }
            }
        }
        return p;
    }

    // Apply one update cell to 'chart'.  Returns false when the update could
    // not be applied (the caller must stop the chain: later updates would be
    // built on a wrong state).
    static bool applyUpdateCell(const std::string& path, ChartData& chart,
                                const S57::DatasetParameters& dspm, UpdateStats& stats)
    {
        stats.file = path;
        std::ifstream in(path, std::ios::in | std::ios::binary);
        if (!in)
        {
            OSG_WARN << "[ReaderWriterS57] cannot open update cell " << path << std::endl;
            return false;
        }
        std::vector<uint8_t> buffer((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
        if (buffer.empty())
        {
            OSG_WARN << "[ReaderWriterS57] empty update cell " << path << std::endl;
            return false;
        }

        I8211::Iso8211Reader rdr;
        I8211::ParseResult pr = rdr.openMemory(buffer);
        if (!pr.ok)
        {
            OSG_WARN << "[ReaderWriterS57] " << osgDB::getSimpleFileName(path)
                     << ": " << pr.message << std::endl;
            return false;
        }

        // cancellation update: announces that the referenced cell is withdrawn
        if (rdr.recordCount() > 0)
        {
            const auto& rec = rdr.record(0);
            bool ok = false;
            std::string edtn = rdr.stringSubfield(rec, "DSID", 0, "EDTN", 0, &ok);
            if (ok && !edtn.empty() && edtn[0] == '0')
            {
                OSG_INFO << "[ReaderWriterS57] " << osgDB::getSimpleFileName(path)
                         << " is a cancellation update (EDTN=" << edtn << "), skipped"
                         << std::endl;
                stats.cancelled = true;
                return true;
            }
        }

        // parse the update's own records; update cells may carry their own
        // DSSI/DSPM, otherwise the BASE cell's parameters are inherited
        S57::DatasetParameters updParams = updateParameters(rdr, dspm);
        ChartData upd;
        parseDataset(rdr, updParams, upd, true);

        for (const VecRec& uv : upd.recs)
        {
            if (uv.kind < 110 || uv.kind > 140) continue;
            if (uv.ruin == 2)                    // ---- delete
            {
                int idx = chart.findSpatial(uv.kind, uv.rcid);
                if (idx < 0) { stats.skipped++; continue; }
                int baseRver = chart.recs[idx].rver;
                // same version: a re-issued update, already applied -> idempotent skip
                if (uv.rver > 0 && baseRver > 0 && uv.rver == baseRver)
                    { stats.skipped++; continue; }
                if (!rverChainOk(baseRver, uv.rver, "vector", uv.rcid, stats.file))
                    { stats.skipped++; continue; }
                chart.recs[idx].deleted = true;
                chart.spatialIndex.erase({chart.recs[idx].kind, chart.recs[idx].rcid});
                stats.deletes++;
            }
            else if (uv.ruin == 3)               // ---- modify (splice by control fields)
            {
                int idx = chart.findSpatial(uv.kind, uv.rcid);
                if (idx < 0) { stats.skipped++; continue; }
                VecRec& base = chart.recs[idx];
                int baseRver = base.rver;
                if (uv.rver > 0 && baseRver > 0 && uv.rver == baseRver)
                    { stats.skipped++; continue; }   // re-issued update
                if (!rverChainOk(baseRver, uv.rver, "vector", uv.rcid, stats.file))
                    { stats.skipped++; continue; }

                VecRec merged = base; merged.ruin = 3; merged.deleted = false;
                if (uv.rver > 0) merged.rver = uv.rver;

                // SGCC edits the coordinate list in place; a bare SG2D/SG3D
                // without SGCC is a full replacement of that list.
                if (!uv.sgcc.empty())
                    merged.pts = applyControl(base.pts, uv.pts, uv.sgcc);
                else if (uv.hasSg2d || uv.hasSg3d)
                    merged.pts = uv.pts;

                // VRPC edits the VRPT pointer list in place; bare VRPT replaces.
                if (!uv.vrpc.empty())
                    merged.links = applyControl(base.links, uv.links, uv.vrpc);
                else if (uv.hasVrpt)
                    merged.links = uv.links;

                chart.recs[idx] = merged;
                chart.updateBounds(merged);
                stats.modifies++;
            }
            else                                 // ---- insert (upsert)
            {
                int idx = chart.findSpatial(uv.kind, uv.rcid);
                if (idx >= 0)
                {
                    if (uv.rver > 0 && chart.recs[idx].rver == uv.rver)
                        { stats.skipped++; continue; }   // re-issued update
                    VecRec merged = uv; merged.ruin = 1; merged.deleted = false;
                    chart.recs[idx] = merged;
                    chart.spatialIndex[{merged.kind, merged.rcid}] = idx;
                    chart.updateBounds(merged);
                    stats.modifies++;
                }
                else
                {
                    chart.addVector(uv);
                    stats.inserts++;
                }
            }
        }

        for (const FeatureRec& uf : upd.features)
        {
            if (uf.ruin == 2)                    // ---- delete
            {
                int idx = chart.findFeature(uf.rcid);
                if (idx < 0) { stats.skipped++; continue; }
                FeatureRec& base = chart.features[idx];
                // same version: re-issued update -> idempotent skip
                if (uf.rver > 0 && base.rver > 0 && uf.rver == base.rver)
                    { stats.skipped++; continue; }
                if (!rverChainOk(base.rver, uf.rver, "feature", uf.rcid, stats.file))
                    { stats.skipped++; continue; }
                base.deleted = true;
                chart.featureIndex.erase(uf.rcid);
                stats.deletes++;
            }
            else if (uf.ruin == 3)               // ---- modify (delta attributes + pointer control)
            {
                int idx = chart.findFeature(uf.rcid);
                if (idx < 0) { stats.skipped++; continue; }
                FeatureRec& base = chart.features[idx];
                if (uf.rver > 0 && base.rver > 0 && uf.rver == base.rver)
                    { stats.skipped++; continue; }   // re-issued update
                if (!rverChainOk(base.rver, uf.rver, "feature", uf.rcid, stats.file))
                    { stats.skipped++; continue; }

                FeatureRec merged = base; merged.ruin = 3; merged.deleted = false;
                if (uf.rver > 0) merged.rver = uf.rver;
                if (uf.prim > 0) merged.prim = uf.prim;
                if (uf.objl > 0) merged.objl = uf.objl;

                // FSPC edits the FSPT pointer list in place; bare FSPT replaces.
                if (!uf.fspc.empty())
                    merged.refs = applyControl(base.refs, uf.refs, uf.fspc);
                else if (uf.hasFspt)
                    merged.refs = uf.refs;

                // ATTF/NATF carry only the changed attributes; merge deltas.
                if (uf.hasAttf || uf.hasNatf)
                    mergeAttributeDelta(merged.attrs, uf.attrs);

                base = merged;
                stats.modifies++;
            }
            else                                 // ---- insert (upsert)
            {
                int idx = chart.findFeature(uf.rcid);
                FeatureRec ins = uf; ins.ruin = 1; ins.deleted = false;
                ins.attrs = withoutDeletes(uf.attrs);
                if (idx >= 0)
                {
                    if (uf.rver > 0 && chart.features[idx].rver == uf.rver)
                        { stats.skipped++; continue; }   // re-issued update
                    chart.features[idx] = ins;
                    chart.featureIndex[uf.rcid] = idx;
                    stats.modifies++;
                }
                else
                {
                    chart.addFeature(ins);
                    stats.inserts++;
                }
            }
        }
        return true;
    }

    // Merge every numbered sibling update cell of 'basePath' in sequence
    // (GB5X01SW.000 -> .001, .002, ...).  The chain stops at the first file
    // that is missing or fails to apply.
    static void applyUpdateCells(const std::string& basePath, ChartData& chart,
                                 const S57::DatasetParameters& dspm)
    {
        std::string dir = osgDB::getFilePath(basePath);
        std::string stem = osgDB::getNameLessExtension(osgDB::getSimpleFileName(basePath));
        std::string baseExt = osgDB::getLowerCaseFileExtension(basePath);
        int num = atoi(baseExt.c_str());
        if (num < 0) return;   // base cells are .000, updates start at .001

        for (++num; num < 1000; ++num)
        {
            char ext[8]; sprintf(ext, "%03d", num);
            std::string f = dir.empty()
                ? (stem + "." + ext) : (dir + "/" + stem + "." + ext);
            if (!osgDB::fileExists(f)) break;

            UpdateStats st;
            if (!applyUpdateCell(f, chart, dspm, st)) break;
            OSG_INFO << "[ReaderWriterS57] applied update "
                     << osgDB::getSimpleFileName(f)
                     << " (+" << st.inserts << " -" << st.deletes
                     << " ~" << st.modifies << ", skipped " << st.skipped << ")"
                     << std::endl;
            if (st.cancelled) break;
        }
    }

    // Convenience wrapper preserving the original single-dataset entry point.
    static osgVerse::FeatureCollection* buildChart(const I8211::Iso8211Reader& rdr)
    {
        std::size_t n = rdr.recordCount();
        if (n == 0) return NULL;

        S57::DatasetParameters dspm;
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto& rec = rdr.record(i);
            if (rec.find("DSPM")) dspm = S57::readDspm(rdr, rec);
            if (rec.find("DSSI")) S57::readDssi(rdr, rec, dspm);
        }

        ChartData chart;
        parseDataset(rdr, dspm, chart);
        return assembleChart(chart, dspm, false);
    }

    // Base cell + sequential merge of its sibling update cells.  Update cells
    // never carry a DSPM record, so the base cell's COMF/SOMF drive the
    // coordinate decoding of every update (known pitfall).
    static osgVerse::FeatureCollection* buildChartWithUpdates(
        const I8211::Iso8211Reader& rdr, const std::string& basePath,
        bool applyUpdates, bool degreesOut, const std::string& textEncoding = "",
        double displayScale = 0.0)
    {
        std::size_t n = rdr.recordCount();
        if (n == 0) return NULL;

        S57::DatasetParameters dspm;
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto& rec = rdr.record(i);
            if (rec.find("DSPM")) dspm = S57::readDspm(rdr, rec);
            if (rec.find("DSSI")) S57::readDssi(rdr, rec, dspm);
        }
        dspm.textEncoding = textEncoding;

        ChartData chart;
        parseDataset(rdr, dspm, chart);
        if (applyUpdates && !basePath.empty()) applyUpdateCells(basePath, chart, dspm);
        return assembleChart(chart, dspm, degreesOut, displayScale);
    }
}  // namespace

class ReaderWriterS57 : public osgDB::ReaderWriter
{
public:
    ReaderWriterS57()
    {
        supportsExtension("verse_s57", "osgVerse pseudo-loader");
        supportsExtension("000", "IHO S-57 ENC base data set (ISO8211)");
        supportsExtension("s57", "IHO S-57 ENC data set (alias)");
        supportsOption("IncludeFeatures", "Add FeatureCollection as UserData of the result Geometry/Image. Default: 0");
        supportsOption("ImageWidth", "Image resolution. Default: 512");
        supportsOption("ImageHeight", "Image resolution. Default: 512");
        supportsOption("ShowMetaObjects",
            "Draw M_QUAL/M_COVR/M_NPUB/... polygons in readImage. Default: 0");
        supportsOption("ApplyUpdates",
            "Merge sibling update cells (.001/.002/...) when the input is a "
            "base cell read from a file. Default: 1");
        supportsOption("TextEncoding",
            "8-bit encoding for ATTF/NATF text at lexical levels 0/1: latin1 "
            "(default), cp1251 or cp1250. Level 2 UCS-2 is always detected.");
        supportsOption("DisplayScale",
            "Optional display scale denominator (e.g. 25000). Features whose "
            "SCAMIN is greater than this value are omitted (S-52 scale minimum). "
            "Default: 0 = keep all features.");
        supportsOption("OutputCRS",
            "Output coordinate system: Local = local tangent plane in metres "
            "(default), WGS84 = geographic degrees (EPSG:4326). readImage "
            "always draws in local metres regardless of this option.");
        supportsOption("ECEF",
            "Convert output geometry to ECEF (EPSG:4978) from WGS84 geographic "
            "coordinates (forces OutputCRS=WGS84 for readNode). readImage is ignored: default 0");
    }

    virtual const char* className() const
    {
        return "[osgVerse] S-57 electronic navigational chart reader";
    }

    // helper shared by the three stream entry points
    static osg::ref_ptr<osgVerse::FeatureCollection> loadCollection(
        const osgS57::I8211::Iso8211Reader& rdr, const Options* options,
        bool forceDegreesOut = false)
    {
        std::string upd = options ? options->getPluginStringData("ApplyUpdates") : "";
        bool applyUpd = (upd.empty() || upd[0] != '0');
        std::string basePath = options ? options->getPluginStringData("S57_BASE_PATH") : "";
        std::string crs = options ? options->getPluginStringData("OutputCRS") : "";
        std::string enc = options ? options->getPluginStringData("TextEncoding") : "";
        std::string scaleStr = options ? options->getPluginStringData("DisplayScale") : "";
        double displayScale = scaleStr.empty() ? 0.0 : atof(scaleStr.c_str());
        bool degreesOut = forceDegreesOut ||
            (crs == "WGS84" || crs == "wgs84" || crs == "EPSG:4326");
        return osgS57::buildChartWithUpdates(rdr, basePath, applyUpd, degreesOut,
                                             enc, displayScale);
    }

    static osg::ref_ptr<osgVerse::FeatureCollection> loadAnyCollection(
        const osgS57::I8211::Iso8211Reader& rdr, const Options* options,
        bool forceDegreesOut = false)
    {
        if (osgS101::isS101Dataset(rdr))
        {
            std::string crs = options ? options->getPluginStringData("OutputCRS") : "";
            std::string scaleStr = options ? options->getPluginStringData("DisplayScale") : "";
            double displayScale = scaleStr.empty() ? 0.0 : atof(scaleStr.c_str());
            bool degreesOut = forceDegreesOut ||
                (crs == "WGS84" || crs == "wgs84" || crs == "EPSG:4326");
            osgS101::Dataset ds = osgS101::parse(rdr);
            return osgS57::assembleS101Chart(ds, degreesOut, displayScale);
        }
        return loadCollection(rdr, options, forceDegreesOut);
    }

    virtual ReadResult readObject(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(fileName));
        lOptions->setPluginStringData("S57_BASE_PATH", fileName);

        std::ifstream in(fileName, std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_HANDLED;;
        return readObject(in, lOptions.get());
    }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(fileName));
        lOptions->setPluginStringData("S57_BASE_PATH", fileName);

        std::ifstream in(fileName, std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_HANDLED;;
        return readNode(in, lOptions.get());
    }

    virtual ReadResult readImage(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<Options> lOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        lOptions->setPluginStringData("STREAM_FILENAME", osgDB::getSimpleFileName(fileName));
        lOptions->setPluginStringData("S57_BASE_PATH", fileName);

        std::ifstream in(fileName, std::ios::in | std::ios::binary);
        if (!in) return ReadResult::FILE_NOT_HANDLED;
        return readImage(in, lOptions.get());
    }

    virtual ReadResult readObject(std::istream& fin, const Options* options) const
    {
        std::vector<uint8_t> buffer((std::istreambuf_iterator<char>(fin)),
                                    std::istreambuf_iterator<char>());
        if (buffer.empty()) return ReadResult::ERROR_IN_READING_FILE;

        osgS57::I8211::Iso8211Reader rdr;
        osgS57::I8211::ParseResult pr = rdr.openMemory(buffer);
        if (!pr.ok)
        {
            OSG_WARN << "[ReaderWriterS57] " << pr.message << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        osg::ref_ptr<osgVerse::FeatureCollection> collection = loadAnyCollection(rdr, options);
        if (!collection) return ReadResult::ERROR_IN_READING_FILE;
        return collection.get();
    }

    virtual ReadResult readNode(std::istream& fin, const Options* options) const
    {
        std::vector<uint8_t> buffer((std::istreambuf_iterator<char>(fin)),
                             std::istreambuf_iterator<char>());
        if (buffer.empty()) return ReadResult::ERROR_IN_READING_FILE;

        osgS57::I8211::Iso8211Reader rdr;
        osgS57::I8211::ParseResult pr = rdr.openMemory(buffer);
        if (!pr.ok)
        {
            OSG_WARN << "[ReaderWriterS57] " << pr.message << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        bool wantEcef = osgVerse::isFeatureECEFOption(options);
        osg::ref_ptr<osgVerse::FeatureCollection> collection = loadAnyCollection(rdr, options, wantEcef);
        if (!collection) return ReadResult::ERROR_IN_READING_FILE;

        osg::ref_ptr<osg::Geode> geode = new osg::Geode; osg::ref_ptr<osg::Geometry> geom;
        for (size_t i = 0; i < collection->features.size(); ++i)
        {
            if (!geom)
            {
                geom = new osg::Geometry; geode->addDrawable(geom.get());
                geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
            }

            osgVerse::Feature* feature = collection->features[i];
            osgVerse::addFeatureToGeometry(*feature, geom.get(), true,
                                           osgS57::featureColor(feature));
            if (geom->getNumPrimitiveSets() > 1024) geom = NULL;
        }

        // expose the original data bounds so callers can frame the camera
        osg::BoundingBox bb = collection->bound;
        if (wantEcef)
        {
            std::string crs; collection->getUserValue("CRS", crs);
            osgVerse::convertNodeToECEF(*geode, crs);
            bb.init();
            for (unsigned int d = 0; d < geode->getNumDrawables(); ++d)
            {
                osg::Geometry* g = dynamic_cast<osg::Geometry*>(geode->getDrawable(d));
                osg::Vec3Array* va = g ? dynamic_cast<osg::Vec3Array*>(g->getVertexArray()) : NULL;
                if (!va) continue;
                for (size_t p = 0; p < va->size(); ++p) bb.expandBy((*va)[p]);
            }
        }
        if (bb.valid())
        {
            geode->setUserValue("BoundMinX", (double)bb.xMin());
            geode->setUserValue("BoundMinY", (double)bb.yMin());
            geode->setUserValue("BoundMinZ", (double)bb.zMin());
            geode->setUserValue("BoundMaxX", (double)bb.xMax());
            geode->setUserValue("BoundMaxY", (double)bb.yMax());
            geode->setUserValue("BoundMaxZ", (double)bb.zMax());
        }

        // CRS metadata propagated from the FeatureCollection
        std::string crsName, datumName;
        double hdat = 0.0;
        collection->getUserValue("CRS", crsName);
        collection->getUserValue("HorizontalDatum", hdat);
        if (wantEcef) crsName = "EPSG:4978";
        if (!crsName.empty()) geode->setUserValue("CRS", crsName);
        if (hdat > 0.0) geode->setUserValue("HorizontalDatum", hdat);

        if (options)
        {
            int toInc = atoi(options->getPluginStringData("IncludeFeatures").c_str());
            if (toInc > 0) geode->setUserData(collection.get());
        }
        return geode.get();
    }

    virtual ReadResult readImage(std::istream& fin, const Options* options) const
    {
        std::vector<uint8_t> buffer((std::istreambuf_iterator<char>(fin)),
                                    std::istreambuf_iterator<char>());
        if (buffer.empty()) return ReadResult::ERROR_IN_READING_FILE;

        osgS57::I8211::Iso8211Reader rdr;
        osgS57::I8211::ParseResult pr = rdr.openMemory(buffer);
        if (!pr.ok)
        {
            OSG_WARN << "[ReaderWriterS57] " << pr.message << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }

        // the raster path scales feature coordinates to pixels, so it always
        // works in local metres regardless of the requested OutputCRS
        osg::ref_ptr<Options> imgOptions = options ?
            static_cast<Options*>(options->clone(osg::CopyOp::SHALLOW_COPY)) : new Options;
        imgOptions->setPluginStringData("OutputCRS", "Local");

        osg::ref_ptr<osgVerse::FeatureCollection> fc = loadAnyCollection(rdr, imgOptions.get());
        if (!fc) return ReadResult::ERROR_IN_READING_FILE;

        std::string wStr = options ? options->getPluginStringData("ImageWidth") : "512";
        std::string hStr = options ? options->getPluginStringData("ImageHeight") : "512";
        int w = atoi(wStr.c_str()), h = atoi(hStr.c_str()); if (w < 1) w = 512; if (h < 1) h = 512;

        osg::ref_ptr<osgVerse::Drawer2D> drawer = new osgVerse::Drawer2D;
        if (options)
        {
            int toInc = atoi(options->getPluginStringData("IncludeFeatures").c_str());
            if (toInc > 0) drawer->setUserData(fc.get());
        }
        drawer->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        drawer->setPixelBufferObject(new osg::PixelBufferObject(drawer.get()));
        drawer->start(false);
        // opaque sea background; a transparent one makes the biggest area
        // feature (which covers the whole cell) look like a blank white image
        drawer->fillBackground(osg::Vec4(214.0f / 255.0f, 233.0f / 255.0f, 248.0f / 255.0f, 1.0f));

        const osg::BoundingBox& bb = fc->bound;
        float spanX = (float)(bb.xMax() - bb.xMin()), spanY = (float)(bb.yMax() - bb.yMin());
        if (spanX < 1e-3f) spanX = 1.0f;
        if (spanY < 1e-3f) spanY = 1.0f;
        // y flipped so that north is up (image rows run downwards)
        osg::Vec2 off(-(float)bb.xMin(), -(float)bb.yMax()), sc((float)w / spanX, -(float)h / spanY);

        // minimal chart palette, mirroring the S-52-ish colours used by the
        // independent s57render GDI+ reference tool
        auto fillColor = [](osgVerse::Feature* f) -> osg::Vec4
        {
            std::string acr; f->getUserValue("ObjectAcronym", acr);
            if (acr == "DEPARE") return osg::Vec4(0.66f, 0.85f, 0.97f, 1.0f);
            if (acr == "LNDARE" || acr == "LNDRGN" || acr == "LNDELV")
                return osg::Vec4(0.886f, 0.839f, 0.690f, 1.0f);
            if (acr == "BUAARE") return osg::Vec4(0.816f, 0.784f, 0.698f, 1.0f);
            if (acr == "DRGARE" || acr == "DMPGRD") return osg::Vec4(0.784f, 0.824f, 0.471f, 1.0f);
            if (acr == "SEAARE") return osg::Vec4(0.647f, 0.647f, 0.784f, 1.0f);
            return osgS57::featureColor(f, osg::Vec4(0.78f, 0.78f, 0.82f, 1.0f));
        };

        // display-priority passes: area fills -> area outlines -> lines -> points
        // (otherwise a cell-wide DEPARE/M_COVR polygon hides everything after it)
        bool showMeta = options &&
            atoi(options->getPluginStringData("ShowMetaObjects").c_str()) > 0;
        for (int pass = 0; pass < 4; ++pass)
        {
            for (size_t i = 0; i < fc->features.size(); ++i)
            {
                osgVerse::Feature* feature = fc->features[i];
                double isMeta = 0.0; feature->getUserValue("IsMetaObject", isMeta);
                if (!showMeta && isMeta > 0.0) continue;   // presentation-only
                GLenum type = feature->getType();
                osgVerse::DrawerStyleData style;

                if (pass == 0 && type == GL_POLYGON)
                    style = osgVerse::DrawerStyleData(fillColor(feature), true);
                else if (pass == 1 && type == GL_POLYGON)
                {
                    double sep = 0.0; feature->getUserValue("_BoundarySeparate", sep);
                    if (sep > 0.0) continue;   // boundary stroked by separate lines
                    style = osgVerse::DrawerStyleData(osg::Vec4(0.16f, 0.24f, 0.31f, 0.55f), false);
                }
                else if (pass == 2 && (type == GL_LINE_STRIP || type == GL_LINE_LOOP))
                {
                    std::string acr; feature->getUserValue("ObjectAcronym", acr);
                    bool major = (acr == "DEPCNT" || acr == "COALNE");
                    style = osgVerse::DrawerStyleData(major ?
                        osg::Vec4(0.12f, 0.24f, 0.35f, 1.0f) :
                        osg::Vec4(0.55f, 0.42f, 0.34f, 0.75f), false);
                }
                else if (pass == 3 && type == GL_POINTS)
                    style = osgVerse::DrawerStyleData(osg::Vec4(0.90f, 0.47f, 0.08f, 0.90f), true);
                else continue;

                osgVerse::drawFeatureToImage(*feature, drawer.get(), off, sc, &style);
            }
        }
        drawer->finish(); return drawer.get();
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_s57");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getFileExtension(fileName);
        }
        return fileName;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_s57, ReaderWriterS57)
