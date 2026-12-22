#include <modeling/Utilities.h>
#include <modeling/Math.h>
#include <pipeline/Utilities.h>
#include <pipeline/Drawer2D.h>
#include <osg/io_utils>
#include <osg/Version>
#include <osg/Geometry>
#include <osg/Geode>
#include <osg/NodeVisitor>
#include <osg/Math>
#include <osg/TriangleIndexFunctor>
#include <osgDB/Options>
#include <osgUtil/Tessellator>
#include <cctype>
#include <cmath>
#include <memory>
#include "FeatureDefinition.h"

namespace
{
    struct TriangleCollector
    {
        std::vector<unsigned int> triangles;
        void operator()(unsigned int i1, unsigned int i2, unsigned int i3)
        { triangles.push_back(i1); triangles.push_back(i2); triangles.push_back(i3); }
    };

    static osg::PrimitiveSet* createDelaunayTriangulation(
            osg::Geometry& geom, const std::vector<osg::ref_ptr<osg::DrawArrays>>& primitives)
    {
        geom.removePrimitiveSet(0, geom.getNumPrimitiveSets());
        for (size_t i = 0; i < primitives.size(); ++i)
            geom.addPrimitiveSet(primitives[i].get());

        osg::ref_ptr<osgUtil::Tessellator> tscx = new osgUtil::Tessellator;
        tscx->setWindingType(osgUtil::Tessellator::TESS_WINDING_ODD);
        // TESS_TYPE_GEOMETRY: all polygons of the geometry are one contour
        // set, so an inner ring passed by addFeatureToGeometry() acts as a
        // hole.  TESS_TYPE_POLYGONS tessellates each polygon separately,
        // which filled holes as overlapping islands instead of cutting them.
        tscx->setTessellationType(osgUtil::Tessellator::TESS_TYPE_GEOMETRY);
        tscx->setTessellationNormal(osg::Z_AXIS);
        tscx->retessellatePolygons(geom);

        osg::TriangleIndexFunctor<TriangleCollector> f; geom.accept(f);
        if (f.triangles.size() < 65535)
            return new osg::DrawElementsUShort(GL_TRIANGLES, f.triangles.begin(), f.triangles.end());
        else
            return new osg::DrawElementsUInt(GL_TRIANGLES, f.triangles.begin(), f.triangles.end());
    }

    static void findAndAddPrimitiveSet(osg::Geometry& geom, osg::PrimitiveSet& p, size_t vStart, bool asNewPrimitiveSet)
    {
        // Reorder vertex indices according to vStart
        osg::TriangleIndexFunctor<TriangleCollector> f; p.accept(f);
        for (size_t i = 0; i < f.triangles.size(); ++i) f.triangles[i] += vStart;

        // Find a suitable existing primitive-set and add to it, or create a new one
        size_t newNumTriangles = f.triangles.size(); bool applied = false;
        if (!asNewPrimitiveSet)
        {
            for (size_t i = 0; i < geom.getNumPrimitiveSets(); ++i)
            {
                if (newNumTriangles < 65535)
                {
                    osg::DrawElementsUShort* de0 = dynamic_cast<osg::DrawElementsUShort*>(geom.getPrimitiveSet(i));
                    if (de0 && de0->getMode() == GL_TRIANGLES)
                    { de0->insert(de0->end(), f.triangles.begin(), f.triangles.end()); applied = true; break; }
                }

                osg::DrawElementsUInt* de = dynamic_cast<osg::DrawElementsUInt*>(geom.getPrimitiveSet(i));
                if (de && de->getMode() == GL_TRIANGLES)
                { de->insert(de->end(), f.triangles.begin(), f.triangles.end()); applied = true; break; }
            }
        }
        
        if (!applied)
        {
            if (newNumTriangles < 65535)
                geom.addPrimitiveSet(new osg::DrawElementsUShort(GL_TRIANGLES, f.triangles.begin(), f.triangles.end()));
            else
                geom.addPrimitiveSet(new osg::DrawElementsUInt(GL_TRIANGLES, f.triangles.begin(), f.triangles.end()));
        }
    }

    static std::string trimCopy(const std::string& s)
    {
        size_t b = 0, e = s.size();
        while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
        return s.substr(b, e - b);
    }

    static std::string lowerCopy(const std::string& s)
    {
        std::string r(s);
        for (size_t i = 0; i < r.size(); ++i)
            r[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(r[i])));
        return r;
    }

    static std::string upperCopy(const std::string& s)
    {
        std::string r(s);
        for (size_t i = 0; i < r.size(); ++i)
            r[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(r[i])));
        return r;
    }

    static bool containsToken(const std::string& s, const char* token)
    { return s.find(token) != std::string::npos; }

    static int parseEpsgCode(const std::string& upper)
    {
        size_t pos = upper.rfind("EPSG");
        if (pos == std::string::npos) return 0;
        size_t p = pos + 4;
        while (p < upper.size() && !std::isdigit(static_cast<unsigned char>(upper[p]))) ++p;
        int code = 0, digits = 0;
        while (p < upper.size() && std::isdigit(static_cast<unsigned char>(upper[p])) && digits < 6)
        { code = code * 10 + (upper[p] - '0'); ++p; ++digits; }
        return digits > 0 ? code : 0;
    }

    struct CRSDescriptor
    {
        enum Kind { LonLatDegrees, LatLonDegrees, WebMercator, UTM, AlreadyECEF, Unsupported };
        Kind kind; int epsgCode;
        CRSDescriptor() : kind(LonLatDegrees), epsgCode(0) {}
    };

    static CRSDescriptor parseFeatureCRS(const std::string& crs0)
    {
        CRSDescriptor desc;
        std::string crs = trimCopy(crs0);
        if (crs.empty()) return desc;
        std::string upper = upperCopy(crs);
        if (containsToken(upper, "GEOGCS") || containsToken(upper, "PROJCS") ||
            containsToken(upper, "GEOGCRS") || containsToken(upper, "PROJCRS"))
        {
            std::string detected = osgVerse::detectFeatureCRSFromWKT(crs);
            if (!detected.empty()) upper = upperCopy(detected);
            else if (containsToken(upper, "PROJCS") || containsToken(upper, "PROJCRS"))
            {
                // Projected WKT without a supported transform: do not pretend it is lon/lat
                desc.kind = CRSDescriptor::Unsupported; return desc;
            }
        }

        if (containsToken(upper, "LATLON") || containsToken(upper, "LAT-LON") ||
            containsToken(upper, "LAT,LON") || containsToken(upper, "LAT LON") ||
            containsToken(upper, "LATITUDE,LONGITUDE"))
        {
            desc.kind = CRSDescriptor::LatLonDegrees; return desc;
        }
        if (containsToken(upper, "ECEF") || containsToken(upper, "4978"))
        { desc.kind = CRSDescriptor::AlreadyECEF; return desc; }
        if (containsToken(upper, "LOCAL") || containsToken(upper, "TILE"))
        { desc.kind = CRSDescriptor::Unsupported; return desc; }

        int code = parseEpsgCode(upper);
        if (code == 4326 || code == 4490)
        { desc.kind = CRSDescriptor::LonLatDegrees; return desc; }
        if (code == 3857 || code == 900913)
        { desc.kind = CRSDescriptor::WebMercator; return desc; }
        if (code == 4978)
        { desc.kind = CRSDescriptor::AlreadyECEF; return desc; }
        if ((code >= 32601 && code <= 32660) || (code >= 32701 && code <= 32760))
        { desc.kind = CRSDescriptor::UTM; desc.epsgCode = code; return desc; }
        if (containsToken(upper, "3857") || containsToken(upper, "900913") ||
            containsToken(upper, "MERCATOR"))
        { desc.kind = CRSDescriptor::WebMercator; return desc; }

        size_t utmPos = upper.find("UTM");
        if (utmPos != std::string::npos)
        {
            size_t p = utmPos + 3;
            while (p < upper.size() && !std::isdigit(static_cast<unsigned char>(upper[p]))) ++p;
            int zone = 0, digits = 0;
            while (p < upper.size() && std::isdigit(static_cast<unsigned char>(upper[p])) && digits < 2)
            { zone = zone * 10 + (upper[p] - '0'); ++p; ++digits; }
            while (p < upper.size() && !std::isalpha(static_cast<unsigned char>(upper[p]))) ++p;
            bool north = (p >= upper.size() || upper[p] != 'S');
            if (zone >= 1 && zone <= 60)
            { desc.kind = CRSDescriptor::UTM; desc.epsgCode = (north ? 32600 : 32700) + zone; return desc; }
        }
        if (containsToken(upper, "4326") || containsToken(upper, "CRS84") ||
            containsToken(upper, "WGS84") || containsToken(upper, "WGS 84") ||
            containsToken(upper, "GEOGCS") || containsToken(upper, "GEOGRAPHIC"))
        { desc.kind = CRSDescriptor::LonLatDegrees; return desc; }

        // No usable transform information: assume the default WGS84 lon/lat degrees
        return desc;
    }

    static osg::Vec3d llaToECEF(const osg::Vec3d& lla,
                                const osgVerse::Coordinate::WGS84& wgs84)
    {
        // Same math as Coordinate::convertLLAtoECEF() but without its polar shortcut,
        // which would collapse high-latitude features (e.g. Antarctica) to one point.
        const double latitude = lla[0], longitude = lla[1], height = lla[2];
        double sinLat = std::sin(latitude), cosLat = std::cos(latitude);
        double N = wgs84.radiusEquator / std::sqrt(1.0 - wgs84.eccentricitySq * sinLat * sinLat);
        return osg::Vec3d((N + height) * cosLat * std::cos(longitude),
                          (N + height) * cosLat * std::sin(longitude),
                          (N * (1.0 - wgs84.eccentricitySq) + height) * sinLat);
    }

    static bool convertVec3ArrayToECEF(osg::Vec3Array& va, const CRSDescriptor& desc)
    {
        if (desc.kind == CRSDescriptor::AlreadyECEF) return true;
        if (desc.kind == CRSDescriptor::Unsupported || va.empty()) return false;

        osgVerse::Coordinate::WGS84 wgs84;
        std::unique_ptr<osgVerse::Coordinate::UTM> utm;
        if (desc.kind == CRSDescriptor::UTM)
        {
            if (desc.epsgCode <= 0) return false;
            utm.reset(new osgVerse::Coordinate::UTM(desc.epsgCode, wgs84));
        }

        for (osg::Vec3Array::iterator it = va.begin(); it != va.end(); ++it)
        {
            osg::Vec3d p(it->x(), it->y(), it->z()), lla;
            switch (desc.kind)
            {
            case CRSDescriptor::LatLonDegrees:
                lla.set(osg::DegreesToRadians(p.x()), osg::DegreesToRadians(p.y()), p.z()); break;
            case CRSDescriptor::WebMercator:
                // Coordinate expects Web Mercator as (northing, easting, height)
                lla = osgVerse::Coordinate::convertWebMercatorToLLA(
                    osg::Vec3d(p.y(), p.x(), p.z()), wgs84); break;
            case CRSDescriptor::UTM:
                lla = osgVerse::Coordinate::convertUTMtoLLA(p, *utm, wgs84); break;
            case CRSDescriptor::LonLatDegrees:
            default:
                lla.set(osg::DegreesToRadians(p.y()), osg::DegreesToRadians(p.x()), p.z()); break;
            }

            osg::Vec3d ecef = llaToECEF(lla, wgs84);
            it->set(static_cast<float>(ecef.x()), static_cast<float>(ecef.y()), static_cast<float>(ecef.z()));
        }
        va.dirty(); return true;
    }

    static bool convertGeometryWithDescriptor(osg::Geometry& geom, const CRSDescriptor& desc)
    {
        osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom.getVertexArray());
        if (!va || !convertVec3ArrayToECEF(*va, desc)) return false;
        geom.dirtyBound(); return true;
    }

    class ECEFGeometryVisitor : public osg::NodeVisitor
    {
    public:
        ECEFGeometryVisitor(const CRSDescriptor& desc, bool& changed)
        :   osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN), _desc(desc), _changed(changed) {}

#if OSG_VERSION_GREATER_THAN(3, 3, 0)
        virtual void apply(osg::Geometry& geom)
        {
            if (convertGeometryWithDescriptor(geom, _desc)) _changed = true;
            traverse(geom);
        }
#else
        virtual void apply(osg::Geode& node)
        {
            for (unsigned int i = 0; i < node.getNumDrawables(); ++i)
            {
                osg::Geometry* geom = dynamic_cast<osg::Geometry*>(node.getDrawable(i));
                if (geom && convertGeometryWithDescriptor(*geom, _desc)) _changed = true;
            }
            traverse(node);
        }
#endif

    protected:
        const CRSDescriptor& _desc; bool& _changed;
    };
}

namespace osgVerse
{
    bool isFeatureECEFOption(const osgDB::Options* options)
    {
        if (!options) return false;
        std::string value = options->getPluginStringData("ECEF");
        if (value.empty()) value = options->getPluginStringData("ConvertToECEF");
        value = lowerCopy(trimCopy(value));
        return value == "1" || value == "true" || value == "yes" || value == "on";
    }

    std::string detectFeatureCRSFromWKT(const std::string& wkt)
    {
        if (wkt.empty()) return "";
        std::string upper = upperCopy(wkt);
        int code = parseEpsgCode(upper);
        if (code == 4326 || code == 4490 || code == 4978 || code == 3857 ||
            code == 900913 || (code >= 32601 && code <= 32660) || (code >= 32701 && code <= 32760))
            return "EPSG:" + std::to_string(code);

        bool projected = containsToken(upper, "PROJCS") || containsToken(upper, "PROJCRS");
        bool geographic = containsToken(upper, "GEOGCS") || containsToken(upper, "GEOGCRS");
        if (projected)
        {
            if (containsToken(upper, "WEB_MERCATOR") || containsToken(upper, "WEB MERCATOR") ||
                containsToken(upper, "PSEUDO-MERCATOR") || containsToken(upper, "PSEUDO_MERCATOR") ||
                containsToken(upper, "MERCATOR_AUXILIARY_SPHERE") ||
                containsToken(upper, "MERCATOR AUXILIARY SPHERE"))
                return "EPSG:3857";

            size_t utmPos = upper.find("UTM");
            if (utmPos != std::string::npos)
            {
                size_t p = utmPos + 3;
                while (p < upper.size() && !std::isdigit(static_cast<unsigned char>(upper[p]))) ++p;
                int zone = 0, digits = 0;
                while (p < upper.size() && std::isdigit(static_cast<unsigned char>(upper[p])) && digits < 2)
                { zone = zone * 10 + (upper[p] - '0'); ++p; ++digits; }
                while (p < upper.size() && !std::isalpha(static_cast<unsigned char>(upper[p]))) ++p;
                bool north = (p >= upper.size() || upper[p] != 'S');
                if (zone >= 1 && zone <= 60)
                    return "EPSG:" + std::to_string((north ? 32600 : 32700) + zone);
            }
            return "";
        }
        if (geographic &&
            (containsToken(upper, "WGS_1984") || containsToken(upper, "WGS 84") ||
             containsToken(upper, "WGS84") || containsToken(upper, "WGS_84")))
            return "EPSG:4326";
        return "";
    }

    bool convertGeometryToECEF(osg::Geometry& geom, const std::string& crs)
    {
        CRSDescriptor desc = parseFeatureCRS(crs);
        if (desc.kind == CRSDescriptor::Unsupported)
        {
            static bool warned = false;
            if (!warned)
            {
                warned = true;
                OSG_WARN << "[FeatureDefinition] CRS \"" << crs
                         << "\" has no direct ECEF transform; conversion skipped" << std::endl;
            }
            return false;
        }
        return convertGeometryWithDescriptor(geom, desc);
    }

    bool convertNodeToECEF(osg::Node& node, const std::string& crs)
    {
        CRSDescriptor desc = parseFeatureCRS(crs);
        if (desc.kind == CRSDescriptor::Unsupported)
        {
            static bool warned = false;
            if (!warned)
            {
                warned = true;
                OSG_WARN << "[FeatureDefinition] CRS \"" << crs
                         << "\" has no direct ECEF transform; conversion skipped" << std::endl;
            }
            return false;
        }
        bool changed = false;
        ECEFGeometryVisitor visitor(desc, changed);
        node.accept(visitor);
        return changed;
    }

    void drawFeatureToImage(Feature& f, Drawer2D* drawer, const osg::Vec2& off,
                            const osg::Vec2& scale, DrawerStyleData* style0)
    {
        const std::vector<osg::ref_ptr<osg::Vec3Array>>& ptList = f.getPointList();
        DrawerStyleData style = (style0 == NULL) ? DrawerStyleData() : (*style0);
#define NEW_VERTEX(v) osg::Vec2(((v)[0] + off[0]) * scale[0], ((v)[1] + off[1]) * scale[1])

        switch (f.getType())
        {
        case GL_POINTS:
            for (unsigned int i = 0; i < ptList.size(); ++i)
            {
                osg::Vec3Array* va = ptList[i].get();
                for (unsigned int j = 0; j < va->size(); ++j)
                {
                    osg::Vec2 v0((*va)[j].x(), (*va)[j].y());
                    drawer->drawCircle(NEW_VERTEX(v0), 1.0f, 1.0f, style);
                }
            }
            break;
        case GL_LINES:
            for (unsigned int i = 0; i < ptList.size(); ++i)
            {
                osg::Vec3Array* va = ptList[i].get();
                for (unsigned int j = 0; j < va->size(); j += 2)
                {
                    osg::Vec2 v0((*va)[j].x(), (*va)[j].y());
                    osg::Vec2 v1((*va)[j + 1].x(), (*va)[j + 1].y());
                    drawer->drawLine(NEW_VERTEX(v0), NEW_VERTEX(v1), style);
                }
            }
            break;
        case GL_LINE_STRIP: case GL_LINE_LOOP:
            if (!ptList.empty())
            {
                bool closed = (f.getType() == GL_LINE_LOOP);
                for (unsigned int i = 0; i < ptList.size(); ++i)
                {
                    std::vector<osg::Vec2f> input; osg::Vec3Array* va = ptList[i].get();
                    for (unsigned int j = 0; j < va->size(); ++j)
                    {
                        osg::Vec2 v((*va)[j].x(), (*va)[j].y());
                        input.push_back(NEW_VERTEX(v));
                    }
                    drawer->drawPolyline(input, closed, style);
                }
            }
            break;
        case GL_POLYGON:
            if (!ptList.empty())
            {
                std::vector<std::vector<osg::Vec2f>> polygon;
                for (unsigned int i = 0; i < ptList.size(); ++i)
                {
                    std::vector<osg::Vec2f> input; osg::Vec3Array* va = ptList[i].get();
                    for (unsigned int j = 0; j < va->size(); ++j)
                    {
                        osg::Vec2 v((*va)[j].x(), (*va)[j].y());
                        input.push_back(NEW_VERTEX(v));
                    }
                    polygon.push_back(input);
                }
                drawer->drawPolygon(polygon, style);
            }
            break;
        default: break;
        }
    }

    void addFeatureToGeometry(Feature& f, osg::Geometry* geom, bool asNewPrimitiveSet, const osg::Vec4& color)
    {
        osg::Vec3Array* va = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
        osg::Vec4Array* ca = dynamic_cast<osg::Vec4Array*>(geom->getColorArray());
        if (!va) { va = new osg::Vec3Array; geom->setVertexArray(va); }

        size_t vStart = va->size();
        if (!ca) { ca = new osg::Vec4Array; geom->setColorArray(ca); }
        if (ca->size() != vStart) ca->resize(vStart);
        geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
        
        const std::vector<osg::ref_ptr<osg::Vec3Array>>& ptList = f.getPointList();
        switch (f.getType())
        {
        case GL_POLYGON:
            if (!ptList.empty())
            {
                osg::ref_ptr<osg::Geometry> geomToTess = new osg::Geometry;
                osg::ref_ptr<osg::Vec3Array> vaToTess = new osg::Vec3Array;
                geomToTess->setVertexArray(vaToTess.get());

                std::vector<osg::ref_ptr<osg::DrawArrays>> polygonsToTess;
                for (unsigned int i = 0; i < ptList.size(); ++i)
                {
                    osg::Vec3Array* subV = ptList[i].get(); size_t s0 = vaToTess->size();
                    vaToTess->insert(vaToTess->end(), subV->begin(), subV->end());
                    polygonsToTess.push_back(new osg::DrawArrays(GL_POLYGON, s0, subV->size()));
                }

                osg::ref_ptr<osg::PrimitiveSet> p = createDelaunayTriangulation(*geomToTess, polygonsToTess);
                vaToTess = static_cast<osg::Vec3Array*>(geomToTess->getVertexArray());
                va->insert(va->end(), vaToTess->begin(), vaToTess->end());
                ca->insert(ca->end(), vaToTess->size(), color);
                if (p.valid()) findAndAddPrimitiveSet(*geom, *p, vStart, asNewPrimitiveSet);
            }
            break;
        default:
            for (unsigned int i = 0; i < ptList.size(); ++i)
            {
                osg::Vec3Array* subV = ptList[i].get();
                va->insert(va->end(), subV->begin(), subV->end());
                ca->insert(ca->end(), subV->size(), color);
            }

            osg::ref_ptr<osg::PrimitiveSet> p = new osg::DrawArrays(f.getType(), 0, va->size() - vStart);
            if (f.getType() < GL_TRIANGLES) geom->addPrimitiveSet(p);
            else findAndAddPrimitiveSet(*geom, *p, vStart, asNewPrimitiveSet);
            break;
        }
    }
}
